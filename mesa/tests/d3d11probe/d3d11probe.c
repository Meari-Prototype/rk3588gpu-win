/*
 * gpu-win/mesa/tests/d3d11probe/d3d11probe.c：D3D11 探针
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：TST-BRD-PROBE
 *
 * 用途：在选中的适配器上逐项运行 D3D11 判据，记录 D3D 用户态驱动（rk3588gpu_umd*.dll）与 GPU 内核驱动
 *   在各条路径上的现状，供开发板对照。程序不改注册表与系统目录；不需要窗口的模式都能在会话 0 运行。
 *
 * 输出约定：每步打印"时刻 步骤 ok 耗时"；判据项打印 TEST <名> PASS|FAIL|SKIP。着色器编译失败等无法
 *   判定的情况记 SKIP，不计 pass 也不计 fail。末行 RESULT，退出码见文末。
 *
 * 流程：
 *   一、-umd <dll>：本机 D3D 用户态驱动冒烟。LoadLibraryA(dll) → 取 OpenAdapter10_2 → 手工填
 *     D3D10DDIARG_OPENADAPTER（Interface = D3D10_0_DDI_INTERFACE_VERSION）→ 走一遍握手 →
 *     pfnGetSupportedVersions 列出驱动上报的 DDI 版本 → pfnCloseAdapter。判据 3 项：umd_load /
 *     umd_open / umd_versions。给了 -umd 而没有选中适配器时（电脑上没有 RK3588）设备测试整段跳过、
 *     不判 FAIL，退出码仅看握手。驱动入口日志在 C:\rock5t\tmp\d3d10umd-<pid>.log。
 *   二、选适配器：CreateDXGIFactory1 → EnumAdapters1 全部列出（序号 / 说明 / 厂商号 / 设备号 / LUID /
 *     显存）。-luid <hi>:<lo>（十六进制，可带 0x）显式指定；缺省先查 D3DKMT_ADAPTERTYPE，排除间接
 *     显示设备（IndirectDisplayDevice 位为 1）与不支持渲染的（RenderSupported 位为 0），再挑说明含
 *     RK3588 且 VendorId 为 0x50434b52 的、序号最小的一个。类型查询失败时不排除该适配器，仅打印一行
 *     原因（写状态码）。选中的打印一行 SELECT（序号、说明、LUID、类型位与原因），被排除的各打印一行
 *     EXCLUDE（间接显示设备、不支持渲染、说明不含 RK3588、厂商号不是 0x50434b52 四种），其余候选打印
 *     NOTE；同一理由仅写一遍，后面的仅写计数。挑不到时列表后 RESULT 带 fail、退出码 2。公共规则在
 *     tests\common\adapterpick.h（纯函数，不调系统接口），单测为同目录的 adapterpick_test.c。给了
 *     -luid 或 -warp 时不走排除规则；设备移除后重建时按同一规则找适配器。
 *   三、建设备：D3D11CreateDevice(pAdapter, D3D_DRIVER_TYPE_UNKNOWN, ...) 依次试 FL 11_1 → 11_0 →
 *     10_1 → 10_0，每个 FL 单独一次调用并打印 HRESULT。运行时不接受高 FL 是预期结果，FL 尝试本身
 *     不计判据。
 *   四、缺省判据 8 项：adapter_select / device_created（任一 FL 建成）/ clear_readback / draw_solid /
 *     vb_draw / upload_sample / copy_region / staging_upload。
 *     clear_readback：64×64 B8G8R8A8 渲染目标 Clear 成 RGBA(0x20,0x40,0x80,0xFF) → CopyResource 到
 *       staging → Map 读回逐像素比对，每通道容差 ±1。
 *     draw_solid：VS 用 SV_VertexID 画全屏三角（不绑顶点缓冲），PS 输出 DYNAMIC 常量缓冲里的颜色
 *       （每次画前 Map(WRITE_DISCARD) 写入），整张渲染目标读回比对。
 *     vb_draw：DYNAMIC 顶点缓冲 + 输入布局，三角仅盖渲染目标中间一块（NDC (-0.6,-0.6)/(0.6,-0.6)/
 *       (-0.6,0.6)，光栅态 CULL_NONE），顶点同色免插值容差，判三角内 4 点与三角外 4 点。
 *     upload_sample：4×4 R8G8B8A8_UNORM（DEFAULT）用 UpdateSubresource 写 16 色图案 → SRV + 点采样
 *       → 全屏三角采样画到渲染目标，判 16 个纹素块的中心像素。
 *     copy_region：4×4 图案纹理 CopySubresourceRegion 到 8×8 底色纹理的 (2,1) 偏移，判拷入区与区外。
 *     staging_upload：staging Map(WRITE) 写图案 → CopyResource 到 DEFAULT → 再拷到另一张 staging
 *       Map(READ) 读回比对。
 *     着色器在运行时用 d3dcompiler_47.dll 的 D3DCompile 编 vs_4_0 / ps_4_0（FL 10_0 即 SM4；DLL 仅
 *     LoadLibraryA 动态取，不链 d3dcompiler.lib，导入表不出现它）。取不到 DLL 或编译失败时着色器项
 *     （draw_solid / vb_draw / upload_sample 与 -hang 的着色器项）记 SKIP；copy_region /
 *     staging_upload 不走着色器，正常运行。
 *     读回失败时取证的写法：首个坏像素坐标、got / want、行首 4 像素原值（全 0 表示 GPU 没写到，
 *     清屏色表示没画上，乱码表示格式或布局错）。
 *   五、-x3：解析完参数就给本进程设一个环境变量（值为 1），D3D 用户态驱动在
 *     CreateDevice 尾部见到它就运行一次"运行时回调整圈 CS 写内存"的冒烟（细节进驱动日志）。开发板
 *     用法为 d3d11probe -x3；电脑上配 -umd <dll> -x3：握手通过后探针手工伪造一次 CreateDevice
 *     （全 0 的回调表），预期冒烟停在回调检查步、CreateDevice 正常返回。判据 x3_createdevice = 调用了
 *     且正常返回。
 *
 * 各模式：与缺省套互斥，给了其中一种就仅运行它的判据项。例外是 -hang，它加在缺省套之后。
 *   -hang [超时 ms]（缺省 10000；电脑上禁止运行：会让本机显卡 TDR、影响桌面）：设备丢失判据。PS 是循环
 *     上界取自常量缓冲（misc.x = 0xFFFFFFFF）的 [loop] 循环，循环体累加进输出颜色（编译器删不掉的
 *     副作用），GPU 要运行远超 2 s，让视频调度器判超时走 TDR。画 → Flush → 限时轮询：每轮补一次清屏 +
 *     Flush 与 EVENT GetData，再查 GetDeviceRemovedReason（DXGI_ERROR_DEVICE_HUNG / _RESET / _REMOVED
 *     之一即 hang_removed PASS，打印具体值；时限到仍为 S_OK 即 FAIL，并打印 Map(DO_NOT_WAIT) 的表现）。
 *     之后释放旧设备、在同一适配器上重建 FL 10_0 设备重新运行 clear_readback（hang_recover）。挂死期间
 *     另建 64 KiB DYNAMIC 顶点缓冲（BIND_VERTEX_BUFFER | CPU_ACCESS_WRITE）→ Map(WRITE_DISCARD) 写
 *     64 B → Unmap，整段单独计时为 hang_alloc：用时小于 500 ms 判 PASS，否则 FAIL 并打印用时；驱动
 *     建批与建 BO 不等分页栅栏时该段是毫秒级。API 返回错误同样判 FAIL 并带 hr。每次打印一行
 *     "hang_alloc took <总> ms (create <c> ms, map+unmap <m> ms)"，可看出慢在建设备还是慢在映射。
 *   -share [-share-loops N]：双进程共享纹理两项，FAIL 行带 step=<具体 API> 与 hr=。
 *     share_legacy：64×64 B8G8R8A8 MISC_SHARED 纹理（BIND_RENDER_TARGET | BIND_SHADER_RESOURCE，即
 *       dwm 建共享渲染目标的用法），Clear 加三块 32×32 纯色 CopySubresourceRegion 画出四象限图样
 *       （不走着色器、不依赖 d3dcompiler_47），EVENT 查询加 Flush 等 GPU 做完（打开方看不到创建方的
 *       读写点，句柄交出去之前必须等完；查询建不成、出错或超时退回 staging 读回），
 *       IDXGIResource::GetSharedHandle 取旧式全局句柄，值经命令行传给子进程。
 *     share_nt：同一张纹理加 D3D11_RESOURCE_MISC_SHARED_NTHANDLE，IDXGIResource1::CreateSharedHandle
 *       出可继承的 NT 句柄（SECURITY_ATTRIBUTES.bInheritHandle=TRUE），
 *       CreateProcess(bInheritHandles=TRUE) 继承保值。D3D10.0 DDI 的驱动可能在建资源或取句柄时直接
 *       拒绝，拒绝时打印 hr 记 FAIL，不影响前一项。
 *     子进程（内部参数 -sharechild <legacy|nt> <句柄十六进制> <luid hi:lo>）：在同一 LUID 的适配器上
 *       自建设备（FL 11_1→10_0）→ OpenSharedResource（旧式）/ OpenSharedResource1（NT）→ staging
 *       读回逐像素比对四象限 → 一行关键行（SHARECHILD …）+ 退出码（0 PASS / 1 FAIL）。子进程的
 *       stdout / stderr 经匿名管道收回（边等边收、不阻塞），逐行加 "    child: " 前缀转印（父进程是
 *       唯一写 stdout 的，顺序确定）；停止响应时由父进程限时（-t 的一半减 2 s，且不超过看门狗的剩余预算）
 *       TerminateProcess 并记 FAIL。子进程仅继承管道写端与 NT 项的共享句柄
 *       （PROC_THREAD_ATTRIBUTE_HANDLE_LIST）。
 *     -share-loops N：子进程把"打开共享纹理 → 关闭"重复 N 次（缺省 1），N 大于 1 时每次关闭后
 *       Flush，让运行时的延迟销毁真正落到 DestroyResource，看门狗按 N 自动抬高；仅在最后一次做
 *       staging 读回比对，每 100 次打印一行 SHARELOOP 进度，某次打开失败即停、FAIL 行带
 *       iter=<第几次>。开发板上用 1000 次核对借来 BO 的 AUTO_VA 在关闭打开侧句柄时回收。
 *     电脑上 NVIDIA 与 WARP 各运行一次、两项都通过，即程序本身正确。
 *   -agedevict [-agedtarget 750..950] [-agedmib 64..8192]：全部离屏，不建窗口。父进程用
 *     UpdateSubresource 写 1536×1536 BGRA 四象限图样，NT 句柄交给 -agedchild 子进程。
 *     子进程设备 A 导入并引用 X；另建设备每台至多填 2 GiB（64 MiB 块），以本进程本地段组的
 *     运行时预算填到目标压力（缺省 0.850、总量上限 6144 MiB）。低于 0.750 记 aged_pressure SKIP；
 *     达标后 A 每 250 ms 清自己的 64×64 目标并 Flush，等待按压力算的宽限期 + 10 s（至多 70 s），
 *     再次引用 X 并 staging 逐字节比对。aged ref / reread 写 UTC hh:mm:ss.fff，驱动汇总与 ETW
 *     负责判逐出。仅配 -warp / -luid / -t；电脑自测用 -warp -agedevict -agedmib 256。
 *   -sharex [-sharexfl <fl>]：扩展资源共享的组合判据，供开发板上对照。开头打印一行
 *     ExtendedResourceSharing=<0|1>（CheckFeatureSupport 的 D3D11_OPTIONS），为 0 时扩展项记 SKIP。
 *     每项 64×64、每个子资源写不同的已知图样（同格式临时纹理 + CopySubresourceRegion，按位拷贝，
 *     不依赖格式语义），等 GPU 完成、父侧 staging 自校验，再取句柄交子进程（内部参数 -sharexchild）
 *     打开、整张 staging 读回逐子资源比对；FAIL 行带 step（create / handle / open / stage / compare）、
 *     子资源号与 HRESULT 或首个坏像素。判据项：sharex_base（旧式句柄）与 sharex_base_nt（NT 句柄）、
 *     sharex_mips（7 级）、sharex_array（4 层）、sharex_mips_array、sharex_fmt_<格式>（扩展格式里
 *     非 YUV 的每一种，TYPELESS 用同族有类型格式做拷贝源与 staging）、sharex_uav、sharex_genmips
 *     （创建方 GenerateMips 后父侧算各级 FNV-1a，子进程按哈希比对 mips 不少于 1 级）、sharex_nobind、
 *     sharex_buffer（带 SHARED 的缓冲：仅记建成、取句柄、打开三步的结果，记 INFO 不判）、
 *     sharex_reject_<项>（BIND_DEPTH_STENCIL、多重采样、RESOURCE_CLAMP、可映射用法、TEXTURECUBE
 *     五种不可共享组合：按整条链判，建资源、取句柄、子进程打开任意一步返回错误即 PASS，三个 HRESULT
 *     都记）。不建窗口。扩展项是否通过取决于驱动能否给出跨进程共享的句柄；reject 项返回错误落在哪一步
 *     以输出为准。
 *     -sharexfl <fl>：按指定的功能等级（10_0 / 10_1 / 11_0 / 11_1）建设备，而不是先试 11_1；用于在
 *     电脑上复现共享资源项的 10_1 结果（WARP 缺省报 11_1）。
 *   -displayable：可显示分配的判据，不建窗口、不上屏。四项判据：
 *     disp_caps：CheckFeatureSupport(D3D11_FEATURE_DISPLAYABLE) 查询成功即 PASS，打印
 *       DisplayableTexture=<0|1> 与 SharedResourceTier=<n>（GPU 内核驱动经
 *       DXGK_DRIVERCAPS.MiscCaps.DisplayableSupport 声明、运行时合成的能力）。
 *     disp_b8g8r8a8 / disp_r16g16f / disp_r10g10a2：三种格式（B8G8R8A8_UNORM、R16G16B16A16_FLOAT、
 *       R10G10B10A2_UNORM）各建一张 64×64 单 mip 纹理，MiscFlags = SHARED | SHARED_NTHANDLE |
 *       SHARED_DISPLAYABLE、绑定 RENDER_TARGET，IDXGIResource1::CreateSharedHandle 出 NT 句柄交第二个
 *       设备（同一 LUID 适配器自建，FL 11_1→10_0）按 ID3D11Device1::OpenSharedResource1 打开，
 *       ClearRenderTargetView 成该格式专有的已知色，EVENT 等完成后整张 staging 读回逐像素比对
 *       （B8G8R8A8 按字节、R16G16B16A16 按半精度、R10G10B10A2 按打包位，容差 ±1 LSB），FAIL 行带
 *       step（create / handle / open / rtv / clear / readback）与 HRESULT 或首个坏像素。
 *       DisplayableTexture=0 时三项 SKIP（运行时声明不支持，建资源没有意义）。
 *     三种格式里仅 B8G8R8A8 在内核能扫描（换算格式 21）；另两种的可显示分配在内核按普通共享的段 1
 *     建（用户态分类后建普通共享，或声明前由内核降回），开发板判据按段号对照。
 *   -window [帧数] [保持秒数]：窗口交换链的屏上判据。开一个 256×256 置顶窗口（左上角在屏幕
 *     (64,64)），在选中适配器上建 BitBlt 模型交换链（B8G8R8A8、2 缓冲、DISCARD），每帧换清屏色、
 *     用全屏三角着色器（vs_full 的 SV_VertexID 全屏三角 + ps_color 常量色）画一个三角、Present(1,0)，
 *     逐帧打印 hr（失败早停），缺省 120 帧。三项为 window_create / swapchain / window_frames。
 *     最后一帧交出、DwmFlush 之后从整屏 DC 取左上 1/4 中心（三角色）与右下 1/4 中心（清屏色）两点，
 *     两点都与最后一帧实际画的颜色相符（±4）时 window_frames 才 PASS。建窗前设 per-monitor DPI 感知（同
 *     -dflip），窗口、客户区与取点都按物理像素，主显示器缩放不是 100% 时 DWM 也不放大窗口；取点那一行末尾
 *     打 GetDpiForWindow（96 = 100%，取不到接口时 0）。三角仅画进左上 1/4 视口：
 *     全屏三角取满视口时清屏色看不见，也无法判断是否翻转。GetDC(hwnd) 读的两点仍打印，标 reference only
 *     （Blt 模型下它读的是驱动 GDI 重定向的位图，GPU 交帧路线下可能不再更新）。之后保持窗口 holdsec
 *     秒（缺省 5）供截图。随后以同样的窗口与画面各建一条 FLIP_SEQUENTIAL 与 FLIP_DISCARD 交换链
 *     （win_flip_seq / win_flip_disc）；flip 模型不更新窗口自己的 GDI 位图，取色走整屏 DC。
 *     每项在 TEST 行之前打印一行 present_cpu：本线程每次 Present 调用的耗时（QPC，不含帧间的 Sleep）
 *     的次数、均值与最大值，以及实际客户区尺寸。
 *     窗口从出现那一刻起就是深灰（404040），直到第一帧画上：背景刷是深灰，先 cloak 再显示，擦成深灰
 *     并 DwmFlush 后再取消 cloak。画面是一次慢速渐变（背景由绿变品红，左上 1/4 的三角由品红变绿青），
 *     每帧最多走满幅的 1/29（帧数少时仅画最后一段，最后一帧颜色不变），每个窗口至少显示 1 秒再撤；
 *     撤窗口时先隐藏、再释放交换链与 DirectComposition 对象，窗口不会在 DestroyWindow 之前退回白底。
 *     可见画面禁止写为频闪：闪烁会诱发光敏性癫痫，这是 P0 安全规则，见 docs/testing/display-safety.md。
 *     -winsize <宽>x<高>：客户区、交换链与视口尺寸（16～8192，缺省 256×256）。尺寸大于屏幕时系统会
 *       把窗口限制在屏幕大小，所以给了 -winsize 时窗口过程放宽最大尺寸（外框按窗口自己的 DPI 算，
 *       AdjustWindowRectExForDpi + GetDpiForWindow，窗口所在显示器的 DPI 与系统 DPI 不同时客户区也不被压小）。
 *     -10bit：BitBlt 模型一项的交换链后备缓冲改用 R10G10B10A2_UNORM（ANGLE 在开发板上建的 10 位
 *       色深后备缓冲），flip 两项仍走 B8G8R8A8。画面、帧数与判据项不变，屏上取点的期望值按 10 位缩
 *       8 位的规则换算（win_expect8：v10 = round(v × 1023)，v8 = round(v10 × 255 ÷ 1023)，与用户态
 *       CPU 读回同一条规则），容差仍 ±4；给了 -10bit 时开头先运行一次该换算的单测（传入最后一帧的三角
 *       与背景两色，与手算值比），打印一行 "10bit expect check"，不进判据。
 *     -winhang [N]（缺省 60，要小于帧数；不配 -warp）：硬件调度打开时，一个组被作业超时杀掉、队列里
 *       正好有呈现拷贝作业，之后桌面与窗口能否恢复。BitBlt 模型一项先正常交 N 帧；第 N+1 帧正常清屏
 *       画三角之后，在同一视口再画一个挂死的三角（与 -hang 同一份 ps_hang，循环上界 0xFFFFFFFF，输出
 *       色与本帧三角相同），接着 Present；之后按原节奏交帧到结束。每帧之后查 GetDeviceRemovedReason：
 *       设备被移除（或 Present 失败）时写一行 hr 与移除原因，停止交帧，窗口保持最后一帧，flip 两项记
 *       SKIP。挂死那一帧 Present 之后排一个 EVENT 查询；查询完成（那一帧的作业结束）或查到设备被移除
 *       时写一行恢复耗时（自那一帧调 Present 起的毫秒数）与其间最长的一次 Present。其余帧交完时还没
 *       恢复的，最后一帧之后按 50 ms 继续查，最多查到自那一帧调 Present 起 10000 ms。判据 win_hang：
 *       恢复耗时不超过 10000 ms，并且是两种结局之一——removed（移除原因是 DXGI_ERROR_DEVICE_HUNG /
 *       _RESET / _REMOVED 之一）；continued（设备没有被移除、其余帧都交成、最后一帧的屏上取点相符）。
 *       结果行写出结局 outcome、恢复耗时 recover_ms、最长 Present max_present_ms 与挂死之后又交成了
 *       多少帧。设备被移除时 window_frames 记 SKIP。
 *   -donotwait：一项 donotwait。画一批带循环的全屏三角（GPU 上有长时间运行的作业）→ Flush → CopyResource 到
 *     staging → Map(READ, D3D11_MAP_FLAG_DO_NOT_WAIT)：首次必须 S_OK 或 DXGI_ERROR_WAS_STILL_DRAWING
 *     且调用本身小于 250 ms（没有阻塞），WAS_STILL_DRAWING 时轮询到成功并逐像素核对已知色；再执行一遍
 *     不带标志的 Map(READ) 必须等到并读对。"忙"出现与否仅打印，不进判据（驱动把 staging 拷贝做成
 *     同步时，等 GPU 发生在拷贝里，Map 时已经空闲）。
 *   -d2dtext：D2D 与 DirectWrite 的文字链。在选中适配器上另建一个带 BGRA_SUPPORT 的设备（不建窗口、
 *     会话 0 可运行）。开发板上开始菜单的图标在、文字全部不显示（位图、亚克力、圆角都对，所有文字与字体图标
 *     都没有，退回 WARP 后全部恢复），本模式用隔离项指出断在哪一环。
 *     d2d_device（BGRA 设备，FL 11_1→10_0 逐个试）与一组隔离项（都在主设备上，不依赖 d2d1.dll）：
 *     d2d_a8_upload（A8_UNORM 整张渐变 + 子框 0xC0 上传后 staging 直读）、d2d_a8_sample（同一张 A8 的
 *     SRV 用 Texture2D.Load(.a) 画灰阶）、d2d_buf_load（R8_UINT typed buffer 4096 B 上传 +
 *     Buffer.Load 画灰阶）、d2d_blend（(ONE,INV_SRC_ALPHA) 预乘半白 → 0x80 灰）、d2d_dualsrc（双输出
 *     PS + (SRC1_ALPHA,INV_SRC1_ALPHA) → 0x80 灰）、d2d_int_attr（R16G16_SINT 全屏三角坐标 + R32_SINT
 *     值 0x80 经整数 VS 输入 → I2F 出坐标、原样经 nointerpolation uint 给 PS → 中心 0x80 灰；这是
 *     D2D 画字 VS 的输入布局形状，R16G16_SINT ×4 + R32_SINT 的实例化 DrawIndexed）。
 *     真 D2D 项画进 512×512 离屏位图，按"文字区非背景像素不少于 150 且空白带干净"判定：d2d_gray
 *     （DirectWrite 中英文灰度）、d2d_clear（ClearType）、d2d_icon（Segoe MDL2 电源字形）、d2d_bold
 *     （粗体）、d2d_italic（斜体）、d2d_emoji（彩色表情带 ENABLE_COLOR_FONT），另有 d2d_warpdiff
 *     （六条带合成画面与 D3D_DRIVER_TYPE_WARP 逐像素逐分量比对，容差 2、差异像素不超过全图 1/400，
 *     超限时打印差异外接框与像素两侧值）。六条带的文本用码点写，与源文件编码无关。
 *     D2D 起手查 A8_UNORM / R8_UNORM 能力，预建 27 个混合态（含 (ONE,INV_SRC_ALPHA) 与
 *     (SRC1_ALPHA,INV_SRC1_ALPHA) 双源），每段文字配 R8_UINT typed BUFFER 的 SRV（字形数据）与一张
 *     B8G8R8A8 中间纹理的 SRV，ClearType 的 PS 是 18 个 LD 的取像素发生器。d2d1 / dwrite 全用 C 调用
 *     （不链库，LoadLibrary 动态取）。着色器项缺 d3dcompiler_47.dll 时 SKIP；d2d1.dll / dwrite.dll
 *     取不到时三项 D2D 画 SKIP。
 *   -appsel：真实 D3D 应用为什么不选本项目的适配器。不建窗口，会话 0 与会话 1 都能运行。
 *     一、列出（本进程，不建设备）：APPSEL-PROC（本进程的编译架构与本机架构，IsWow64Process2；x64 版
 *     在 ARM64 开发板上是 x64 仿真进程）、APPSEL-ADAPTER（EnumAdapters1 每个适配器的
 *     DXGI_ADAPTER_DESC3 全部字段，加 CheckInterfaceSupport(IDXGIDevice / ID3D10Device) 的 hr 与驱动
 *     版本）、APPSEL-KMT（D3DKMTOpenAdapterFromLuid 后 KMTQAITYPE_ADAPTERTYPE 的位名、DRIVERVERSION、
 *     UMDRIVERNAME 的 DX10 / DX11 / DX12 三档）、APPSEL-UMDFILE（DX11 档驱动文件的 PE 架构、有无资源
 *     节、文件版本）、APPSEL-OUTPUT（EnumOutputs 的输出名、桌面坐标、AttachedToDesktop）、
 *     APPSEL-ORDER（EnumAdapters1 与 EnumAdapterByGpuPreference 三种偏好的顺序）、APPSEL-CACHE
 *     （DXGI 适配器缓存的注册表值）、APPSEL-GPUPREF（UserGpuPreferences）、APPSEL-LISTING（列完时本
 *     进程是否已装进本项目的驱动与 d3d10warp.dll）、APPSEL-UMDLOAD（仅对本项目的驱动文件：本进程
 *     直接 LoadLibrary 它）。
 *     二、逐项建设备，每项一个子进程（内部参数 -appsel-one <n>，模块装上不卸，子进程才分得清本项新装
 *     了什么）：n=0..14 为 D3D11CreateDevice(NULL, HARDWARE) 的功能等级组与 flags 组合；n=15 为
 *     D3D11CreateDevice(NULL, WARP) 对照；n=16 为 D3D12CreateDevice(NULL, FL 11_0)；n=17+2k 与
 *     n=18+2k 为第 k 个适配器（D2D / ANGLE 写法与仅要 11_0 的写法）。每项一行 APPSEL n=.. api=..
 *     adapter=.. drv=.. fl_req=.. flags=.. hr=.. fl=.. luid=.. dev=aN umd=0/1 warp=0/1 pre=.. ms=..
 *     pid=.. mods=<本项新装的模块，大小写照装载名>；子进程崩溃或超时由父进程补一行 hr=child_*。末尾
 *     APPSEL-SUMMARY 一行与 RESULT 行（pass = 运行完成的项，fail = 崩溃、超时或没出行的项；仅作诊断，不
 *     判对错）。
 *     识别本项目的驱动时认转发 DLL rk3588gpu_umd.dll 与两份真驱动 rk3588gpu_umd_arm64.dll、
 *     rk3588gpu_umd_x64.dll，以及 32 位 x86 版 rk3588gpu_umd_x86.dll（WoW64 进程读
 *     UserModeDriverNameWow，直接装它，不经转发 DLL）；umd= / pre= / APPSEL-LISTING /
 *     APPSEL-UMDLOAD 三个名字都认，本进程装了任一份即 umd=1。x86 版由
 *     mesa/tests/d3d11probe/build-x86.ps1 编译（exe 名仍是 d3d11probe.exe：驱动的放行名单仅认这个
 *     名字）。APPSEL-PROC 对 x86 进程注明走 WoW64。
 *   -fl101：特性级别 10_1 的能力判据。先在选中适配器上正常建主设备（FL 11_1→10_0 逐个试），再自建
 *     一台仅给 {10_1} 的设备运行各项，着色器一律 *_4_1：fl101_dev_101（仅给 {10_1}：必须建成且取得
 *     10_1，后面各项都用这台设备）、fl101_dev_list（给 {11_0, 10_1, 10_0}：建成且 FL 不低于 10_1，
 *     打印获得的功能等级）、fl101_msaa_caps（8 个常用格式 CheckMultisampleQualityLevels(4) 不少于 1，打印
 *     4x / 8x 档数与 CheckFormatSupport 的 MULTISAMPLE_RENDERTARGET / _LOAD / _RESOLVE 位）、
 *     fl101_indep_blend（两个渲染目标用不同混合态）、fl101_cube_array（TextureCubeArray，2 个立方体
 *     共 12 面各一色）、fl101_gather4（4×4 纹理 red 通道逐纹素不同，Gather 在 (0.5,0.5) 与带
 *     int2(1,0) 偏移各取一次）、fl101_lod（64×64 七级 mip 纹理，CalculateLevelOfDetail(Unclamped) =
 *     2.0）、fl101_ms_depth（4x MSAA 深度纹理清 0.75、左半画 0.25，再当 Texture2DMS<float> 逐采样
 *     Load 读回）、fl101_sampleinfo（GetDimensions 的 sampleinfo 与 GetSamplePosition 的 samplepos）、
 *     fl101_raster_ms（GetRenderTargetSampleCount / GetRenderTargetSamplePosition，ResolveSubresource
 *     解析到单采样再读回）。多重采样资源都用 D3D11_STANDARD_MULTISAMPLE_PATTERN 建（位置跨厂商可比）。
 *     每项失败打印首个坏像素与 got / want，各项细节行以 "    FL101" 开头。缺 d3dcompiler_47.dll 时
 *     着色器项 SKIP；软件屏（softpipe）没有 MSAA，msaa_caps / ms_depth / sampleinfo / raster_ms 在
 *     4x 档数为 0 时记 SKIP。加 -ms16 时另跑 fl101_sampleinfo16 与 fl101_raster_ms16：同两项的判据换成
 *     16 宽的目标与 D3D 标准 16x 位置，先打印 R8G8B8A8_UNORM 的 16x 档数，0 档判 FAIL。
 *   -dcomp [帧数] [保持秒数]（要会话 1）：合成交换链的 Present 判据。在选中适配器上另建
 *     BGRA_SUPPORT 设备，三项 dcomp_composition（CreateSwapChainForComposition + DirectComposition
 *     visual）/ dcomp_hwnd_flip（FLIP_SEQUENTIAL）/ dcomp_hwnd_blt（DISCARD），每项一个 256×256 置顶
 *     窗口，仅用 Clear 加 CopySubresourceRegion 画（左上 128×128 块色 (0,255,153)、其余底色
 *     (255,0,B)，B 每项不同），最后一帧 DwmFlush 后从整屏 DC 把客户区 BitBlt 回来逐像素比对（±4，
 *     跳过鼠标指针周围 128×128）。画面是慢速渐变，窗口出现时即深灰，每个窗口至少显示 1 秒再撤。
 *   -gs：几何着色器判据。在主设备上运行各项，着色器 gs_4_0 / vs_4_0 / ps_4_0，64×64 R8G8B8A8 渲染目标
 *     读回按矩形区域逐像素核对（±2）：
 *     gs_passthru（三角形进、三角形出，GS 把 xy 放大 2 倍）、gs_point_sprite（一次画 4 个点，GS 各
 *     展开成 4 顶点的带）、gs_restart（一个点输出两条带，中间 RestartStrip）、gs_cull（四个象限各一个
 *     四边形，alpha = 0 的两个象限 GS 输出 0 个顶点）、gs_primid（8 个三角形的颜色仅由 SV_PrimitiveID
 *     算出）、gs_indexed（三角形列表、16 位索引、StartIndexLocation = 2、BaseVertexLocation = -1）、
 *     gs_indexed_strip16（带索引的三角形带，16 位 0xFFFF 与 32 位 0xFFFFFFFF 切断各一次，专用
 *     CULL_BACK 光栅态）、gs_instanced（DrawInstanced(6, 2, 0, 1) 加 PER_INSTANCE 实例缓冲，颜色仅由
 *     SV_PrimitiveID 决定，x 按实例数据平移）、gs_indexed_instanced（DrawIndexedInstanced(24, 2, 0, 0, 0)
 *     恒等 16 位索引，GS 用输出数量不定的动态拓扑）、gs_drawauto（先用 VS 流输出写 6 个顶点，再以该
 *     缓冲为顶点缓冲调 DrawAuto）、gs_adjacency（TRIANGLELIST_ADJ 两个图元，GS 画出图元本身与邻接
 *     顶点组成的三角形）、gs_adj_nogs（仅有 VS 和 PS 的 TRIANGLELIST_ADJ，邻接顶点组成的三角形与中间
 *     十字必须为空）、gs_so_dynamic（输出数量随输入变化的 GS 加流输出）、gs_adj_strip_restart（带索引
 *     的 TRIANGLESTRIP_ADJ，索引中间一个 0xFFFF 切断）、gs_streamout（CreateGeometryShaderWithStreamOutput
 *     加 SO_STATISTICS，流输出缓冲逐 float 核对）、gs_so_vs（用 VS 字节码调
 *     CreateGeometryShaderWithStreamOutput）、gs_max_output（一个点输出 256 个顶点的带，盖满整条横带）、
 *     gs_big（一帧 32 次大绘制，每次 60000 顶点，累计超过每批 64 MiB heap，驱动必须在一帧中途换批次）。
 *     Create*Shader 失败的项打印 hr 记 FAIL，后面的项正常运行（GS 没建成就不画，不会把 _ADJ 拓扑交给
 *     驱动）；没有 d3dcompiler_47.dll 时着色器项 SKIP。驱动建不成 GS 时各项各打印 hr 记 FAIL。
 *   -so：不带几何着色器的流输出判据（ANGLE 变换反馈的写法）。流输出对象都用 VS 字节码建，声明为
 *     SV_Position + COLOR0，32 B/顶点；缓冲预先填哨兵，读回逐 float 核对，没写的位置必须还是哨兵；
 *     SO_STATISTICS 与 SO_OVERFLOW_PREDICATE 同时查：
 *     so_overflow（128 B 缓冲画 2 个三角形：written 1、needed 2、溢出 TRUE，第 4 个顶点位置不动）、
 *     so_append（第一次绘制后用偏移 -1 重绑同一缓冲、清一次屏再画第二个三角形，6 个顶点依次接上）、
 *     so_offset（从第 64 字节绑）、so_instanced（DrawInstanced(3, 2)，VS 的 x 加 SV_InstanceID）、
 *     so_indexed（顶点缓冲第 0 个是占位顶点，DrawIndexed(6, 1, 1)，索引打乱顺序，必须 written =
 *     needed = 2、不溢出、按索引顺序核对）、so_strip（TRIANGLESTRIP 4 个顶点，必须 written = needed =
 *     2，第 1 个三角形是奇数图元，拆成列表时首顶点不动、后两个顶点换序）、so_strip_cut（带索引的
 *     TRIANGLESTRIP，图元重启处断开，断开后奇偶从头算）、so_draw_now（流输出两个三角形后同一帧把该
 *     缓冲当顶点缓冲画，中间不读回流输出缓冲）、so_draw_frames（连续 3 帧，每帧 A、B 两个缓冲先重置成
 *     哨兵，4 步流输出交替读写，每步之后马上把刚写的缓冲画到下半屏）、so_drawauto（两次流输出共 6 个
 *     顶点，同一帧 DrawAuto 画出两个三角形；再以顶点缓冲偏移 96 B 调 DrawAuto）。so_drawauto 的顶点数
 *     在 WARP 与 NVIDIA 上是 3、在 Intel 上是 6，两种都算过并在输出行注明。
 *   -query：查询与谓词的判据，仅走 D3D11 的公开接口，不看驱动内部。每项一行 TEST <名>
 *     PASS|FAIL <实测值>：query_occl（64×64 目标上画正中 32×32 像素的四边形，计数必须精确等于 1024，
 *     同时读回确认像素真的画上了）、query_occl_pred（画一次必须 TRUE，Begin / End 之间不画必须
 *     FALSE）、query_pred_true / query_pred_false（SetPredication(PredicateValue = FALSE)：谓词为真时
 *     那一笔画出来，为假时一个像素都不许出现）、query_timestamp（Frequency 不为 0、Disjoint 为 FALSE、
 *     两个时间戳递增，两次之间插入全屏重片元的绘制（按第一次量到的每笔 GPU 时间放大到 8 ms 上下），
 *     墙钟用不睡节拍的等待量，三次里最好的一次 GPU 时间与 QPC 墙钟之比落在 0.1x～10x；GPU 那一段
 *     短于 50 微秒时不判比值）、query_pipeline（IAVertices = 6、IAPrimitives = 2、
 *     VSInvocations = 6 精确相等，PSInvocations 与 CInvocations 不小于预期）、query_occl_stats（遮挡与
 *     管线统计同时进行：遮挡记它自己那两段（不小于 2 × 1024），统计的 PSInvocations 不小于 1024；
 *     后开始的接管、结束时把通道还给先开始的）、query_donotflush（GetData
 *     带 D3D11_ASYNC_GETDATA_DONOTFLUSH：提交前回 S_FALSE，End 之后、Flush 之前的那次仅记不判，Flush
 *     之后必须轮询到 S_OK）。没有 d3dcompiler_47.dll 时要画画的项 SKIP。
 *   -offer [-pressure <MiB>]：DXGI 让出与收回探针。在选中适配器上仅建 FL 10_1 设备（与开发板上驱动
 *     上报的接口一致；-warp 也建 10_1，作为完整驱动的参照）。建 2048×2048 B8G8R8A8（16 MiB）DEFAULT
 *     纹理，经 staging 写图样、等 GPU 做完；调 IDXGIDevice2::OfferResources(LOW) → ReclaimResources
 *     取 pDiscarded，再调 IDXGIDevice4 的 OfferResources1 / ReclaimResources1（带 ALLOW_DECOMMIT）取
 *     三态结果；映射中的 DYNAMIC 资源与 IMMUTABLE 资源两种反例各调一次，记 HRESULT。给了 -pressure N
 *     时先让出第五张 16 MiB 纹理，再建 ceil(N/16) 张 16 MiB 渲染目标并清屏制造压力，然后收回并读回。
 *     每一步一行 offer=<hr> reclaim=<hr> discarded=<TRUE|FALSE|n/a> readback=<match|mismatch|rewrite-ok|...>；
 *     报丢弃（或 NOT_COMMITTED）时不比旧内容，改写图样后再读回比对。唯一判据 offer_ran：探针本身
 *     运行完成。HRESULT 与 pDiscarded 是记录，不代表支持与否；退出码 0 表示运行完成，不表示让出被驱动支持。
 *   -presentcaps：零拷贝两条路的能力探针。三段各打印一行，前两段仅记录、不判失败，第三段读回不一致才
 *     判失败：
 *     ① comp_swapchain / buf0_shared：选中适配器上 CreateSwapChainForComposition（B8G8R8A8_UNORM、
 *       2 缓冲、FLIP_SEQUENTIAL，本驱动按共享资源建后备缓冲），对缓冲 0 调
 *       IDXGIResource::GetSharedHandle 与 IDXGIResource1::CreateSharedHandle，各打印返回码与句柄是否
 *       为空——回答 Vulkan 能否直接导入 DXGI 自己的交换链缓冲；
 *     ② presentation：dcomp.dll 动态 LoadLibraryA + GetProcAddress("CreatePresentationFactory")（不链
 *       dcomp.lib），对本设备取 IPresentationFactory，打印 IsPresentationSupported() 与
 *       IsPresentationSupportedWithIndependentFlip()——回答本项目的适配器上 Presentation API 是否可用；
 *       取不到时打印原因（gle 或 hr）；
 *     ③ copy1080p：1920×1080 B8G8R8A8_UNORM 两张 DEFAULT 纹理（RT | SRV 绑定，即 dwm 的用法），
 *       staging 图样填源，CopyResource 20 次，每次"拷贝 + EVENT 查询等完成"计一次耗时（End → Flush →
 *       轮询 GetData，5 s 作为最后的处理防拖看门狗），打印均值与最大值；之后 staging 读回逐像素比对。判据两项：
 *       presentcaps_ran（探针自己的基础设施都完成）与 copy_readback（读回一致，不一致打印首个坏像素）。
 *     另打三行仅记录、不判：qai_dflip / qai_iflip（按本设备适配器的 LUID 打开后 D3DKMTQueryAdapterInfo
 *     的类型 19 与 28）、hwcomp（每个输出的 IDXGIOutput6::CheckHardwareCompositionSupport 标志）。
 *     本机没有名字含 RK3588 的适配器时退到第 0 个并打印 NOTE。
 *   -d3d111：D3D11.1 接口探针。四项判据：d3d111_ifaces（QI 取得 ID3D11Device1 / ID3D11DeviceContext1 /
 *     IDXGIDevice2——运行时在这台设备上给出 11.1 一层的 API 表面，与驱动报不报 11.1 DDI 无关）、
 *     d3d111_clearview（ID3D11DeviceContext1::ClearView 把 64×64 渲染目标清成第一种色，staging 读回
 *     逐像素比对）、d3d111_discard（DiscardResource 后先读回记内容是否还在（规格上未定义，仅记录），
 *     再清成第二种色读回：设备没有被移除且第二次读回一致才 PASS）、d3d111_vs_cb1（64 槽 float4 的
 *     DEFAULT 常量缓冲按 first=16 / num=16 绑进 VS 的 b0，VS 读窗口第 0 个 float4 画全屏三角读回比对；
 *     另用 VSGetConstantBuffers1 读回绑定核对缓冲与偏移。first / num 都取 16 的倍数：MSDN 规定二者
 *     必须是 16 个常量的倍数，否则运行时把整个调用丢掉）。CheckFeatureSupport 六项（threading /
 *     doubles / d3d10_x 硬件选项 / d3d11 选项 / 架构信息 / 最低精度）原样打印，不判。缺
 *     d3dcompiler_47.dll 时着色器项 SKIP。本机没有 RK3588 名字的适配器时退到第 0 个并打印 NOTE。
 *   -dflip：直接翻转的屏上探针。盖住主显示器的无边框窗口 + 翻页模型交换链（3 缓冲、B8G8R8A8_UNORM、
 *     FLIP_DISCARD），三段各约 2 秒：仅有应用窗口 / 正中盖一个 320×200 深灰小窗 / 撤掉小窗。画面是
 *     固定深灰底（0.10,0.10,0.12）加一个 48×48 青绿方块按时间平移，每帧仅挪方块。打印窗口与交换链
 *     尺寸、类型 19 / 28 的查询（复用 -presentcaps 的写法，仅记录）、每段帧数，以及每段一行呈现方式的计数
 *     （每帧取一次 IDXGISwapChainMedia::GetFrameStatisticsMedia 的 CompositionMode，仅记录）。建窗前设 per-monitor
 *     DPI 感知（Win10 1703 及以上用 SetProcessDpiAwarenessContext(V2)，旧系统退回 SetProcessDPIAware），
 *     窗口与交换链按主显示器的物理像素。判据 dflip：交换链建成、小窗建成、三段各至少 1 帧、正常退出。
 *   -hwfq：硬件翻转队列的排队探针。盖住主显示器的无边框窗口 + 翻页模型交换链（6 缓冲、B8G8R8A8_UNORM、
 *     FLIP_DISCARD、最大帧延迟 6），让 dwm 把应用交换链提升为独立翻转，系统把带目标时刻的第 3 版
 *     翻页成批交给驱动。三段：Present(1,0) 约 3 秒、Present(2,0) 约 3 秒、以 Present(2,0) 交 6 帧后立即释放
 *     交换链与窗口（队列里仍有未显示的帧，取消路径到达驱动；释放之前打一行未显示的帧数）。前两段每帧
 *     取帧统计，按 PresentCount 与 SyncRefreshCount 的增量算每帧占的刷新次数，段末打印 last present count；
 *     三段每帧另取一次 IDXGISwapChainMedia::GetFrameStatisticsMedia 的 CompositionMode，结束打一行 hwfq mode
 *     （仅记录）。
 *     判据 hwfq_seg1 / hwfq_seg2：至少 60 帧、Present 不失败、有统计的帧里间隔相符的不少于 90%；
 *     hwfq_exit：段 3 的 6 帧都交成、正常退出。
 *     -cancel（只随 -hwfq）：段 3 之后（其窗口撤下至少 1 s）另运行一段 Presentation API：呈现管理器把
 *     6 笔排到 400～650 ms 之后，150 ms 后 CancelPresentsFrom 全部取消（见 run_hwfq_cancel）。画面静止，每块缓冲
 *     同一深灰底加正中同一方块。判据 hwfq_seg3_cancel 只出 PASS 或 SKIP（reason= 写出失败的一步与 HRESULT）。
 *     呈现缓冲带 SHARED_DISPLAYABLE：dwm 只对可显示的缓冲做独立翻转与叠加层，不带时整段合成，取消到不了
 *     驱动。建缓冲之前查 B8G8R8A8_UNORM 的 D3D11_FORMAT_SUPPORT2_DISPLAYABLE，不报时这一段 SKIP；presentation 一行
 *     的行尾写出缓冲的 MiscFlags 与这一查询的结果。
 *   -vrr：带撕裂许可的直接翻转。窗口、交换链与画面同 -dflip，交换链另带 DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING，
 *     每帧 Present(0, DXGI_PRESENT_ALLOW_TEARING)；帧间按 49、52、55、58 帧每秒四档轮换（每档 -seconds 秒，
 *     缺省 2 秒），四档都在常见 Adaptive-Sync 范围 48~60 Hz 之内。每档打印提交帧数、取到帧统计的帧数、
 *     PresentCount 增量的中位数与 SyncQPCTime 间隔的中位数。判据 vrr_49 / vrr_52 / vrr_55 / vrr_58 只看
 *     Present 没有失败（随帧刷新的效果由板上另一组判据判）。画面：固定深灰底加一个 48×48 青绿方块按时间
 *     平移，不整屏换色。
 *   -pdur：呈现时长的查询与设置。窗口、交换链与画面同 -dflip（不带撕裂许可）。取 IDXGISwapChainMedia
 *     （DXGI 1.3，经 dxgi1_6.h 带进来），对 416667、417083、333333、200000 四个值调
 *     CheckPresentDurationSupport 并打印两个最接近值；第一个值的 ClosestSmallerDuration 非 0 时用它调
 *     SetPresentDuration，以 24 帧每秒提交 -seconds 秒（缺省 2 秒），打印帧统计的间隔中位数，最后
 *     SetPresentDuration(0)。判据 pdur_query：四次查询都返回 S_OK；pdur_present：间隔中位数与那个值相差
 *     不超过 2%（列为 0 时这一项 SKIP，现在的用户态驱动一律回 0/0）。
 *   -oneframe：判 BitBlt 模型的帧仅交一帧时有没有在约 300 ms 内上屏（D3D9 走同一个 GPU 拷贝程序，
 *     仅交一帧时屏上落后一帧；-window 每项连着交 120 帧，后一帧会把前一帧带上屏，无法测出）。窗口、
 *     画面与屏上取点同 d3d9probe 的 -tri：256×256 置顶窗口固定在 (64,64)，出现即深灰；BitBlt 模型
 *     交换链（B8G8R8A8、2 缓冲、DISCARD）；深灰底上依次绿、蓝、黄三个三角形各一幅，每幅仅交一帧、
 *     保持约 1.1 秒；每次 Present 后约 300 ms、DwmFlush 三次，从整屏 DC 取三角形中心 (128,145) 与
 *     客户区角 (8,8)（±4）。判据 one_window、one_draw1..3、one_scr_in1..3、one_scr_bg1..3。DPI 感知与
 *     取点行末的 GetDpiForWindow 同 -window（d3d9probe -tri 不设 DPI 感知，两者只在缩放 100% 时同构）。
 *   -mpo：叠加平面的屏上探针。在指定显示器正中开不盖满屏的无边框窗口，翻页模型交换链 3 缓冲、
 *     B8G8R8A8_UNORM、FLIP_DISCARD、窗口化；-scaled 时交换链取窗口的一半大小并用 DXGI_SCALING_STRETCH。
 *     先逐个输出记 IDXGIOutput2::SupportsOverlays 与 IDXGIOutput3::CheckOverlaySupport(B8G8R8A8_UNORM)
 *     的标志，接口取不到记 n/a。画面是固定深灰底（0.10,0.10,0.12）加一个 48×48 青绿方块：移动段约
 *     220 像素/秒水平平移，静止段停在窗口正中。每秒取一次 IDXGISwapChainMedia::GetFrameStatisticsMedia
 *     的 CompositionMode，结束时打印 composed / overlay / none / failure / n/a 的计数，仅记录、不进判据。
 *     判据 mpo：交换链建成、两段各至少 1 帧、Present 不失败。
 *   -mpoyuv：YUV 合成交换链的屏上探针。在指定显示器正中开无边框窗口，经 DirectComposition 的 surface
 *     handle 建一条 YUV 合成交换链（NV12 或 YUY2、DXGI_SWAP_CHAIN_FLAG_YUV_VIDEO、FLIP_SEQUENTIAL、
 *     2 缓冲），让 dwm 有机会把它提成 YUV 叠加平面。先逐个输出记 IDXGIOutput3::CheckOverlaySupport 与
 *     IDXGIOutput4::CheckOverlayColorSpaceSupport 的回答，再记交换链的颜色空间与 SetColorSpace1 的
 *     返回值；每秒采一次 CompositionMode，仅记录。帧内容：NV12 由视频处理器把 BGRA 画面转到交换链
 *     缓冲，输出颜色空间取 -cs；YUY2 由 CPU 按 -cs 的矩阵把两种颜色换成 YCbCr 写进暂存纹理，再拷进
 *     交换链缓冲，没有矩阵的颜色空间该项 SKIP。画面仅有固定深灰底与一个 48×48 青绿方块（平移后停在
 *     正中）。-scaled 时交换链宽高取窗口的一半、再向下取整为偶数（4:2:0 的采样要求），交换链缓冲、
 *     BGRA 画布、暂存纹理与两个视图都按这个尺寸建，visual 上用 SetTransform 设 2 倍缩放把画面放大到
 *     整个窗口；交换链小于 16 时判 FAIL。判据：交换链建成、两段各至少 1 帧、Present 不失败。合成
 *     交换链建不成、或设备没有可用的视频处理器时该项 SKIP，写出返回码与失败的调用。
 *   -dswap：DXGI 解码交换链的屏上探针。-display 指定显示器，-scaled 时纹理取窗口的一半；照浏览器的条件建解码交换链：指定显示器正中的 960×540 无边框
 *     窗口，NV12、D3D11_BIND_DECODER、不共享、ArraySize = -slices（2～8，缺省 4）的解码纹理数组，经
 *     IDXGIFactoryMedia::CreateDecodeSwapChainForCompositionSurfaceHandle
 *     （DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO、pRestrictToOutput = NULL）挂到 DirectComposition 的
 *     visual 上。每层的画面先把 BGRA 画布（固定深灰底加一个 48×48 青绿方块）经视频处理器转成单层
 *     NV12 中间纹理，再 CopySubresourceRegion 拷进数组的第 k 层；每层拷完打印一行 dswap slice k
 *     marker，写方块在屏上的横纵坐标与边长（供 capture-check.ps1 比对）。SetSourceRect /
 *     SetTargetRect / SetDestSize / SetColorSpace 各打印一行 HRESULT。-cs 的 6 / 7 / 8 换成
 *     DXGI_MULTIPLANE_OVERLAY_YCbCr_FLAGS（6 = NOMINAL_RANGE，7 = 0，8 = NOMINAL_RANGE | BT709）。
 *     每 500 ms 用 PresentBuffer(k, 1, 0) 交下一层，直到 -seconds 秒，每秒采一次叠加模式。前 25 次交帧
 *     各打印一行 dswap present n=，其后只打印失败的交帧，结束时打印 dswap present total= failed=；
 *     每行打印后即写出标准输出，重定向到文件时脚本当即能读到。判据 dswap：纹理与交换链建成、
 *     每次 PresentBuffer 回 S_OK、至少交 2 × 层数次；合成状态仅记录。纹理建不成（WARP 没有解码器）、
 *     IDXGIFactoryMedia 取不到或交换链建不成时 SKIP，写出失败的调用与返回码。画面符合 P0 防闪烁规则：
 *     底色固定，仅方块的位置每 500 ms 变一次。
 *   -hdr10：HDR10 输出的屏上探针。在指定显示器上开一个盖满该显示器的无边框窗口 + 翻页模型交换链
 *     （3 缓冲、R10G10B10A2_UNORM、FLIP_DISCARD、窗口化），把交换链设成 RGB_FULL_G2084_NONE_P2020，
 *     并交 HDR10 静态元数据（BT.2020 原色、最大母版亮度 600 cd/m2、MaxCLL 600、MaxFALL 400）。
 *     IDXGISwapChain3 的 CheckColorSpaceSupport / SetColorSpace1 与 IDXGISwapChain4 的 SetHDRMetaData
 *     各打印一行结果；接口取不到时打印 n/a，不算失败。画面整段静止：深灰底（约 10 cd/m2）上一排四个
 *     200×200 灰块，按 ST2084（PQ）编码约 100、200、400、600 cd/m2。判据 hdr10：交换链建成、至少
 *     交一帧、Present 不失败。
 *   -longwin <秒数>：长时窗口，设备移除后重建设备与交换链。窗口与 -window 同构：置顶窗口在 (64,64)，
 *     出现时深灰，缺省 256×256（-winsize 可改）；画面是固定深灰底（0.10,0.10,0.12）加左上 1/4 视口
 *     里一个固定青绿三角（0.00,0.80,0.70），每帧画同一幅、Present(1,0)、Sleep(16) 泵消息，运行满给定的
 *     墙钟秒数。画面静止，不渐变、不按帧换色。用途是原地升级驱动时长时间开着窗口：Present 或常量缓冲
 *     的 Map 返回 DXGI_ERROR_DEVICE_REMOVED / DXGI_ERROR_DEVICE_RESET 时，记下调用名、HRESULT 与
 *     GetDeviceRemovedReason()，释放交换链、后备缓冲、视图、着色器、上下文与设备，用同一适配器按原
 *     特性级别重建再继续；重建时每 250 ms 重新枚举适配器并尝试，最多 15 秒，适配器按公共规则识别，
 *     不沿用移除前的 LUID，每次失败写出步骤与 HRESULT。末尾打印 removals / rebuilds / rebuild_failures
 *     与帧数，判据 longwin：重建都成功、最后一帧成功（没有移除时重建 0 次算通过；一帧都没交出去判
 *     失败）。运行满秒数后最多再等 15 s 收尾，设备被反复移除时不会无法收尾。
 *   -fsfront：独占全屏主表面的读回判据。适配器可由 -luid <hi>:<lo> 显式指定。独占全屏的 BitBlt 模型交换链（1 缓冲、DISCARD、
 *     B8G8R8A8_UNORM）：SetFullscreenState(TRUE) 之后运行时让本驱动建主表面，分配带 F_SCANOUT；GPU
 *     内核驱动从 WDDM 3.0 的编译档起不给它报 CpuVisible，CPU 映射（D3DKMTLock2）返回 0xC000000D，读回
 *     若按 CPU 拷贝走就什么也拷不到。后备缓冲清成一个静止的深灰（0.10,0.10,0.12）后仅交一帧，
 *     IDXGIOutput::GetDisplaySurfaceData 把前缓冲读进 STAGING 纹理，Map 后比对中心与四角（容差 4），
 *     随后退出全屏。目的面带 CPU 读写（运行库要求目的面带 CPU 写权限，仅给读权限时在运行库内返回
 *     DXGI_ERROR_INVALID_CALL）；读回前写出全屏状态、选用的输出与包含输出是否相同、两边适配器的 LUID
 *     与目的面描述，失败时整组写进 FAIL 原因。读回是一组变体，每种写一行 hr（入口两种、目的面
 *     STAGING 与 DEFAULT 两种、格式用输出当前模式的格式与 B8G8R8A8_UNORM 两种、一条改用包含输出、
 *     一条 FLIP_DISCARD 交换链进全屏再读），另有本板能到达驱动的一条：交换链的可显示缓冲（0x21，
 *     CPU 映射不了）拷进 STAGING。前缓冲的变体全都到不了驱动时用它判。判据一行 TEST fs_front，写出
 *     采用的读回路径。画面仅有一帧、纯色、不闪烁。
 *   -wsicaps：HDR / 10 位交换链、呈现等待与独占全屏的取证探针。换驱动包、换显示布置之后，按同一套
 *     动作复查 DXGI 一侧的事实：共享纹理的三种格式与句柄、输出的 HDR 状态、合成交换链的色彩空间与
 *     帧统计、窗口交换链的全屏切换、DirectComposition 视与窗口链的从属关系。五段，每段把 DXGI 的
 *     返回值原样写出，段内的失败仅记 hr、不打断后面的段：
 *     段 A（不开窗口）三种格式（B8G8R8A8_UNORM、R10G10B10A2_UNORM、R16G16B16A16_FLOAT）各建一张
 *       256×256 的 SHARED | SHARED_NTHANDLE、RENDER_TARGET | SHADER_RESOURCE 纹理并
 *       CreateSharedHandle，再逐个输出打印 IDXGIOutput6::GetDesc1 的设备名、矩形、BitsPerColor、
 *       ColorSpace 与 MaxLuminance。
 *     段 B 三种格式各建一条合成交换链（FLIP_SEQUENTIAL、2 缓冲、ALPHA IGNORE），经 DirectComposition
 *       视觉绑到窗口；色彩空间 0、1、12 各打印 CheckColorSpaceSupport、SetColorSpace1 与 SetHDRMetaData
 *       （BT.2020、最大母版亮度 600 cd/m2、MaxCLL 600、MaxFALL 400）的结果；90 帧逐帧取
 *       GetLastPresentCount 与 GetFrameStatistics（hr 的变化、首次成功的帧号、DISJOINT 次数、其它失败
 *       的 hr、两个计数之差的最小与最大、SyncRefreshCount 是否前进）；停止呈现后 100 ms 与 DwmFlush
 *       后各取一次统计；再最小化 30 帧、用第二个同色窗口完全盖住 30 帧，各打印 Present1 的返回码与
 *       统计是否前进。
 *     段 C 对段 B 的 8 位合成链调 SetFullscreenState(TRUE, 主输出)，并打印 GetFullscreenState 与
 *       GetContainingOutput（合成交换链进全屏按文档应被拒）。
 *     段 D 用盖满主显示器的窗口建 FLIP_DISCARD 与 FLIP_SEQUENTIAL 两条窗口链（不带标志）：前台与
 *       键盘焦点、MakeWindowAssociation、交 30 帧、SetFullscreenState(TRUE) 与耗时、不调
 *       ResizeBuffers 交一次、ResizeBuffers、交 90 帧、停留不少于 3 s 并取停止对照、退全屏、
 *       ResizeBuffers、交 30 帧；两遍之间间隔不少于 3 s。
 *     段 E 在同一窗口上让合成链（30,30,36）与窗口链（26,26,31）交接：解除视觉、释放窗口链后立即
 *       重建、ClearState 加 Flush 之后重建、最后重新绑合成链，每次切换停留不少于 2 s 供截图区分画面
 *       属于谁。
 *     画面静止：同一个无边框窗口（缺省 480×270，-size 可改），客户区固定深灰 26,26,31 从窗口出现到
 *     结束不变，段 D 的全屏窗口同为深灰；不换色、不闪烁。判据一行 TEST wsicaps，仅按"五段都执行完"
 *     判：判的是探针自己的基础设施是否完整，不判返回值对错。
 *   -stereo [-fullscreen]：系统立体开放情况的探针。查询只读，不开窗口；每项一行 D11P-STEREO <名> …：
 *     windowed_enabled 打印 IDXGIFactory2::IsWindowedStereoEnabled 的值；modes 逐个输出口打印
 *     IDXGIOutput1::GetDisplayModeList1(B8G8R8A8_UNORM, DXGI_ENUM_MODES_STEREO) 的个数、其中 Stereo =
 *     TRUE 的条数与前 8 条的宽高刷新率（适配器没有输出口时这项 SKIP），同一口再打两行仅记录的
 *     数据：modes_disabled 是加 DXGI_ENUM_MODES_DISABLED_STEREO 后的条数与立体条数（系统立体开关关闭时
 *     DXGI 只在带这一位时列出立体模式），kmt 是 D3DKMTOpenAdapterFromGdiDisplayName 取到的 VidPN 源号、
 *     D3DKMTGetDisplayModeList 的条数与 Flags.Stereo 条数，以及 IDXGIOutput6::GetDesc1 的色彩空间
 *     （dxgkrnl 在源处于 HDR 时去掉立体模式）；array_share 建一张两层数组
 *     纹理（B8G8R8A8、64×64、MISC_SHARED | MISC_SHARED_NTHANDLE）取 NT 句柄交子进程（内部参数
 *     -stereochild，同一 LUID 适配器自建设备）OpenSharedResource1，建纹理与子进程打开的两个 hr 仅
 *     记录、不判（核对 WDDM 1.2 要求的两层纹理数组跨进程共享）。带 -fullscreen 时再运行 fullscreen
 *     一项：在第一个有立体模式（Stereo = TRUE）的输出口上建盖住该输出的无边框窗口，
 *     CreateSwapChainForHwnd 建直接全屏的立体交换链（desc1.Stereo = TRUE，尺寸与刷新率取该口优先匹配
 *     桌面分辨率的立体模式），后备缓冲是两层的数组（层 0 左、层 1 右），左层清深灰 (0.15,0.15,0.15)、
 *     右层清深青 (0.10,0.25,0.25)，呈现 120 帧不换色，退出全屏收尾；Present 的 hr 仅记录。建链失败
 *     （系统不建立体交换链也是答案）时这项记 SKIP reason=create_failed，没有任何输出口有立体模式时记
 *     SKIP reason=no_stereo_modes。除 SKIP 外判据口径与 -wsicaps 相同：PASS / FAIL 仅反映探针自己的
 *     基础设施（工厂、窗口、视图、子进程）有没有执行完，被测调用的 hr 一律是数据。
 *   -rotate：交换链缓冲身份轮换的判据。自建 BGRA_SUPPORT | VIDEO_SUPPORT 设备，rot_rtv / rot_uav /
 *     rot_vp_out 各用一条无窗口、无 visual 的 64×64 双缓冲 FLIP_SEQUENTIAL 合成交换链。仅在建链后
 *     取一次缓冲 0、建一次各视图，连续六帧复用；每次 Present(0,0) 前读回中心四像素，分别验证 Clear、
 *     UAV Clear 与视频处理器输出视图跟随缓冲身份轮换。视频项同帧再画到普通 BGRA RENDER_TARGET 纹理
 *     作逐字节参照。会话 0 建合成交换链失败、或 UAV 建链不支持其 usage 时记带 HRESULT 的 SKIP；建视图
 *     等其它失败仍是 FAIL。
 *
 * 公共开关：
 *   -warp：选 Microsoft Basic Render Driver 适配器（等同它的 -luid；列出好几个时取最后一个，开发板上
 *     有 3 个且都是 WARP），任何选适配器的模式可带；不与 -luid / -swdll / -appsel 同用。
 *   -fl10：主设备与 BGRA 设备都仅试 FL 10_0（复刻开发板上驱动的档），任何模式可带。
 *   -swdll <dll>：设备改建在 D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_SOFTWARE, LoadLibrary(dll)) 上
 *     （电脑上用 x64 版 d3d10umd 运行真 D3D11 运行时）；本进程没设 RK_D3D10_SW 时自动设 1。适配器列表
 *     按原样打印，不要求选中。注意 x8-run.ps1 的 -Sw 是另一回事：它给本驱动设 RK_D3D10_SW=1（软件档），
 *     不是 WARP。
 *   -t <超时 ms>：看门狗时限。各模式按自己的时长自动抬高（-hang / -window / -share-loops / -dcomp /
 *     -d2dtext / -donotwait / -presentcaps / -d3d111 / -dflip / -hwfq / -vrr / -pdur / -oneframe / -mpo /
 *     -mpoyuv / -dswap / -hdr10 / -longwin / -fsfront / -wsicaps / -appsel 各一段）。
 *   -selftest-crash：仅验证崩溃取证这条路径（写空指针），不运行任何测试套。崩溃时增加异常地址、模块名
 *     与模块内偏移，并在 C:\rock5t\tmp\dumps 写小转储；CRASH 与 RESULT 行的格式不变。
 *   -h：打印用法。
 *
 * 结果行：RESULT pass=<p> fail=<f> exit=<码> fl=<11_1|11_0|10_1|10_0|none> adapter="<Description>"。
 *   SKIP 项不计入 pass / fail。退出码：0 = 全对；1 = 判据有 FAIL；2 = 没选到适配器（列表已打印）；
 *         3 = DXGI 工厂建失败；4 = TIMEOUT（-t 看门狗）；10 = abort()；64 = 用法错误；
 *         0xC0000005 等 = 崩溃（CRASH 段）。
 *
 * 用法：d3d11probe [-luid <hi>:<lo>] [-umd <dll 路径>] [-x3] [-hang [超时 ms]] [-share [-share-loops N]] [-sharex]
 *                  [-displayable] [-window [帧数] [保持秒数] [-winsize <宽>x<高>] [-10bit] [-winhang [N]]] [-donotwait] [-d2dtext] [-appsel] [-fl10] [-fl101 [-ms16]] [-swdll <dll>]
 *                  [-dcomp [帧数] [保持秒数]] [-gs] [-so] [-query] [-offer [-pressure <MiB>]] [-presentcaps]
 *                  [-d3d111] [-dflip] [-hwfq [-cancel]] [-vrr [-seconds S]] [-pdur [-seconds S]] [-oneframe]
 *                  [-mpo [-display N] [-size <宽>x<高>] [-seconds S] [-hold H] [-scaled]]
 *                  [-mpoyuv [-display N] [-size <宽>x<高>] [-seconds S] [-hold H] [-scaled] [-cs N] [-fmt nv12|yuy2]]
 *                  [-dswap [-display N] [-slices N] [-seconds S] [-scaled] [-cs N]]
 *                  [-hdr10 [-display N] [-hold H]] [-longwin <秒数>] [-fsfront] [-wsicaps [-size <宽>x<高>]]
 *                  [-stereo [-fullscreen]] [-rotate] [-agedevict [-agedtarget 千分比] [-agedmib MiB]]
 *                  [-warp] [-selftest-crash] [-t <超时 ms>] [-h]
 * 编译：mesa/tests/build-tests.ps1 -Arch x64|arm64（clang-cl /W4 /WX，链 dxgi.lib d3d11.lib dbghelp.lib；
 *       d3d10umddi.h 从 ..\if_re\packages 的 WDK 包 Include\um + Include\shared，见 build-tests.ps1）。
 * 板上：wddm 变体装好、x1-umd.ps1 -Install 之后，会话 0 直接运行，取 stdout 与
 *   C:\rock5t\tmp\d3d10umd-*.log 对照。
 */
#include <windows.h>
#include "probe_umd_id.h"
#include <initguid.h>
#include <dxgi.h>
#include <dxgi1_2.h> /* IDXGIResource1::CreateSharedHandle（share_nt） */
#include <d3d11.h>
#include <d3d11_1.h> /* ID3D11Device1::OpenSharedResource1（share_nt 的子进程） */
#include <d3d10umddi.h>
#include <dxgi1_6.h> /* -appsel：IDXGIFactory6::EnumAdapterByGpuPreference、IDXGIAdapter4::GetDesc3 */
#include <d3d12.h>   /* -appsel 的 D3D12CreateDevice 一项（d3d12.dll 运行时动态取，不链导入库） */
#include <presentation.h> /* -presentcaps 的 IPresentationFactory（MIDL 头，C 模式带 vtbl；
                          * IID 头里仅有 EXTERN_C 声明，本文件用 initguid.h + DEFINE_GUID 自定） */
#ifndef _NTDEF_
typedef LONG NTSTATUS; /* d3dkmthk.h 要 NTSTATUS（windows.h 不给） */
#endif
#include <d3dkmthk.h> /* D3DKMTOpenAdapterFromLuid / QueryAdapterInfo（gdi32 导出，已链 gdi32.lib） */
#include <psapi.h>    /* K32EnumProcessModules（kernel32 导出） */
#include <dbghelp.h>  /* MiniDumpWriteDump（dbghelp 导出，已链 dbghelp.lib） */
#include <timeapi.h>  /* timeBeginPeriod / timeEndPeriod（winmm 导出，已链 winmm.lib） */
#pragma comment(lib, "advapi32.lib") /* 读 DXGI 适配器缓存的注册表（advapi32 在 build-tests 系统 DLL 白名单里） */

#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h> /* -dflip 的方块位置按时间平移（fmod） */

/* 缺省选适配器的公共规则（纯函数，不调任何系统接口）。mesa\tests\d3d11probe\build-x86.ps1
 * 不把 tests\common 加进 include 路径，因此这里按相对路径 include。 */
#include "../common/adapterpick.h"

#define PROBE_VERSION "1.61 (winsize max per window dpi)"
#define RT_SIZE 64u
#define CHECK_TOL 1 /* 每通道容差 /255（Clear 的值应精确，留 ±1 给驱动内部舍入） */

/* 清屏颜色：RGBA(0x20, 0x40, 0x80, 0xFF)；B8G8R8A8 内存序是 B,G,R,A */
#define CLR_R 0x20
#define CLR_G 0x40
#define CLR_B 0x80
#define CLR_A 0xFF

enum {
   EXIT_PASS = 0,
   EXIT_FAIL = 1,
   EXIT_NO_ADAPTER = 2,
   EXIT_DXGI = 3,
   EXIT_TIMEOUT = 4,
   EXIT_ABORT = 10,
   EXIT_USAGE = 64,
};

static const char *volatile g_step = "startup";
static char g_adapter[256] = "?";
static uint32_t g_timeout_ms = 20000;
static int g_pass, g_fail;
static int g_x3;
static int g_hang;                /* -hang（设备丢失判据；电脑上禁止运行） */
static uint32_t g_hang_to_ms = 10000; /* -hang 的 GetDeviceRemovedReason 轮询上限 */
static int g_share;               /* -share（双进程共享纹理判据） */
static uint32_t g_child_to_ms = 20000; /* -share 每个子进程的收割限时（-t 的一半减 2 s） */
static const char *g_sharechild_kind; /* 内部参数 -sharechild（父进程起的子进程角色） */
static unsigned long long g_sharechild_handle;
static LUID g_sharechild_luid;
static unsigned g_sharechild_loops = 1; /* -sharechild 第 4 参（-share-loops 传下来的打开次数） */
static unsigned g_share_loops = 1;      /* -share-loops N（子进程反复打开 / 关闭共享纹理 N 次） */
static int g_sharex;                    /* -sharex（扩展资源共享的组合判据） */
static int g_displayable;               /* -displayable（可显示分配的判据） */
static int g_rotate;                    /* -rotate（交换链身份轮换判据） */
static const char *g_sharexchild_name;  /* 内部参数 -sharexchild（父进程起的子进程角色，sharex_<名>） */
static int g_sharexchild_nt;            /* 子进程用 NT 句柄打开（0 = 旧式 OpenSharedResource） */
static unsigned long long g_sharexchild_handle; /* 父进程交下来的共享句柄值 */
static LUID g_sharexchild_luid;         /* 父进程用的适配器 */
static unsigned long long g_sharexchild_hash[6]; /* genmips 的 mips 不少于 1 级哈希（父侧 GenerateMips 后算） */
static unsigned g_sharexchild_hashes;   /* 上面的个数，0 = 子进程按期望图样逐字节比对 */
static int g_sharexfl;                   /* -sharexfl <fl>（0 = 不指定，按 11_1→10_0 逐个试） */
static int g_window;                    /* -window（窗口交换链出图） */
static uint32_t g_win_frames = 120;     /* -window [frames] [holdsec] */
static uint32_t g_win_hold_ms = 5000;
static uint32_t g_win_w = 256u;         /* -winsize <宽>x<高>：-window 三项的客户区与交换链尺寸 */
static uint32_t g_win_h = 256u;
static int g_win_size_given;            /* 给了 -winsize：放宽窗口的最大尺寸，看门狗按面积加预算 */
static int g_win_r10;                   /* -10bit：-window 的 BitBlt 项后备缓冲用 R10G10B10A2_UNORM */
static int g_winhang;                   /* -winhang：-window 的 BitBlt 项在交帧中途提交一个挂死的 draw */
static uint32_t g_winhang_at = 60u;     /* -winhang [N]：先正常交 N 帧，第 N+1 帧带挂死的 draw */
static int g_win_removed;               /* -winhang 之后设备被移除：flip 两项不再运行 */
static int g_donotwait;                 /* -donotwait（Map 的 DO_NOT_WAIT 判据） */
static int g_d2dtext;                   /* -d2dtext（D2D / DirectWrite 文字链判据） */
static int g_fl10;                      /* -fl10：主设备与 BGRA 设备都仅试 FL 10_0 */
static int g_appsel;                    /* -appsel（真实应用选卡诊断） */
static int g_appsel_one = -1;           /* 内部参数 -appsel-one <n>（-appsel 父进程起的子进程，第 n 项） */
static int g_fl101;                     /* -fl101（特性级别 10_1 的能力判据） */
static int g_fl_ms16;                   /* -ms16（只与 -fl101 同用：另判 16x 的采样信息与光栅化解析） */
static const char *g_swdll;             /* -swdll <dll>（设备建在 D3D_DRIVER_TYPE_SOFTWARE 的这个驱动上） */
static HMODULE g_swmod;                 /* -swdll 装进来的模块（NULL = 建在选中的适配器上） */
static int g_dcomp;                     /* -dcomp（三类交换链的屏上逐像素判据） */
static int g_gs;                        /* -gs（几何着色器判据） */
static int g_warp;                      /* -warp（选 Microsoft Basic Render Driver 适配器，等同它的 -luid） */
static int g_so;                        /* -so（不带几何着色器的流输出的组合判据） */
static int g_query;                     /* -query（查询与谓词的组合判据） */
static int g_offer;                     /* -offer（DXGI 让出与收回探针） */
static unsigned g_offer_pressure_mib;   /* -offer 的可选 -pressure <MiB>，0 = 不制造压力 */
static int g_offer_pressure_given;      /* 区分“没给”与 -pressure 0 */
static int g_agedevict, g_agedchild;     /* 导入设备与填充设备同属子进程，预算按进程查询 */
static unsigned g_aged_target = 850, g_aged_mib = 6144;
static int g_aged_args;
static unsigned long long g_aged_handle;
static LUID g_aged_luid;
static int g_presentcaps;               /* -presentcaps（零拷贝两条路的能力探针） */
static int g_d3d111;                    /* -d3d111（D3D11.1 接口探针） */
static int g_dflip;                     /* -dflip（直接翻转的屏上探针） */
static uint32_t g_dflip_seconds;        /* -dflip 的 -seconds：第 1 段秒数，0 = 缺省的 DFLIP_SEG_MS */
static int g_hwfq;                      /* -hwfq（硬件翻转队列的排队探针） */
static int g_hwfq_cancel;               /* -hwfq 的 -cancel：段 3 之后另运行呈现管理器的取消一段 */
static int g_vrr;                       /* -vrr（带撕裂许可的直接翻转，四档帧率轮换） */
static int g_pdur;                      /* -pdur（呈现时长的查询与设置） */
static int g_selftest_crash;             /* -selftest-crash（显式验证崩溃取证，不进测试套） */
static int g_oneframe;                  /* -oneframe（仅交一帧的 BitBlt 模型窗口，屏上取点） */
static int g_mpo;                       /* -mpo（叠加平面的屏上探针） */
static int g_mpo_display = 0;           /* -mpo 的 -display N（从 1 起），0 = 主显示器 */
static uint32_t g_mpo_w = 960u;         /* -mpo 的 -size <宽>x<高>，窗口客户区 */
static uint32_t g_mpo_h = 540u;
static uint32_t g_mpo_seconds = 6u;     /* -mpo 的移动段秒数 */
static uint32_t g_mpo_hold;             /* -mpo 的静止段秒数（0 = 仅交一帧） */
static int g_mpo_scaled;                /* -mpo 的 -scaled：交换链取窗口的一半大小，DXGI_SCALING_STRETCH */
static int g_mpo_args;                  /* 给过只随 -mpo 的参数（不带 -mpo 时报用法错） */
static int g_hdr10;                     /* -hdr10（HDR10 输出的屏上探针） */
static uint32_t g_hdr10_hold = 20u;     /* -hdr10 的 -hold 秒数，缺省 20 */
static int g_disp_args;                 /* 给过 -display / -hold（-mpo、-mpoyuv 与 -hdr10 共用） */
static int g_mpoyuv;                    /* -mpoyuv（YUV 合成交换链的屏上探针） */
static int g_mpoyuv_yuy2;               /* -mpoyuv 的 -fmt yuy2；0 = NV12 */
static uint32_t g_mpoyuv_cs = 8u;       /* -mpoyuv 的 -cs：交换链与视频处理器输出的颜色空间 */
static int g_mpoyuv_args;               /* 给过只随 -mpoyuv 的参数（-fmt） */
static int g_dswap;                     /* -dswap（DXGI 解码交换链的屏上探针） */
static uint32_t g_dswap_seconds = 8u;   /* -dswap 的呈现秒数 */
static uint32_t g_dswap_slices = 4u;    /* -dswap 的 -slices：解码纹理数组的层数 */
static uint32_t g_dswap_cs = 8u;        /* -dswap 的 -cs：SetColorSpace 的 YCbCr 标志与视频处理器输出 */
static int g_dswap_args;                /* 给过只随 -dswap 的参数（-slices） */
static int g_cs_args;                   /* 给过 -cs（-mpoyuv 与 -dswap 共用这个选项名） */
static int g_hold_args;                 /* 给过 -hold（-dswap 不接受） */
static int g_longwin;                   /* -longwin（长时窗口，设备移除后重建） */
static uint32_t g_longwin_seconds = 1u; /* -longwin 的秒数（给了 -longwin 才用；缺省不启动该模式） */
static int g_fsfront;                   /* -fsfront（独占全屏主表面的读回判据） */
static int g_stereo;                    /* -stereo（系统立体开放情况的探针） */
static int g_stereo_fullscreen;         /* -stereo 的 -fullscreen：再运行全屏立体交换链一项 */
static int g_stereochild;               /* 内部参数 -stereochild（array_share 父进程起的子进程角色） */
static unsigned long long g_stereochild_handle; /* -stereochild 第 1 参：父进程交下来的 NT 共享句柄值 */
static LUID g_stereochild_luid;         /* -stereochild 第 2 参：父进程用的适配器 */
static HRESULT probe_create_device(IDXGIAdapter1 *ad, UINT flags, const D3D_FEATURE_LEVEL *fls, UINT nfl,
                                   ID3D11Device **dev, D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx);

/* ---- 崩溃 / abort / 超时取证（wgltri 同款的最小版） ------------------------------------------------- */
static void
print_crash_address(const EXCEPTION_RECORD *record)
{
   HMODULE module = NULL;
   const ULONG_PTR address = (ULONG_PTR)record->ExceptionAddress;
   fprintf(stderr, "CRASH: address 0x%llx", (unsigned long long)address);
   if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCSTR)record->ExceptionAddress, &module)) {
      char path[MAX_PATH];
      const char *name = "(unknown module)";
      DWORD length = GetModuleFileNameA(module, path, (DWORD)sizeof(path));
      if (length > 0 && length < sizeof(path)) {
         const char *slash = strrchr(path, '\\');
         const char *forward = strrchr(path, '/');
         if (forward && (!slash || forward > slash)) {
            slash = forward;
         }
         name = slash ? slash + 1 : path;
      }
      fprintf(stderr, " location %s+0x%llx\n", name,
              (unsigned long long)(address - (ULONG_PTR)module));
   } else {
      fprintf(stderr, " location=(no module)\n");
   }
}

static void
write_crash_dump(EXCEPTION_POINTERS *ep)
{
   static const char *const dirs[] = { "C:\\rock5t", "C:\\rock5t\\tmp", "C:\\rock5t\\tmp\\dumps" };
   char path[MAX_PATH];
   for (unsigned i = 0; i < sizeof(dirs) / sizeof(dirs[0]); ++i) {
      if (!CreateDirectoryA(dirs[i], NULL)) {
         DWORD gle = GetLastError();
         if (gle != ERROR_ALREADY_EXISTS) {
            fprintf(stderr, "CRASH: dump directory failed path=\"%s\" gle=%lu\n", dirs[i], gle);
            return;
         }
      }
   }
   snprintf(path, sizeof(path), "C:\\rock5t\\tmp\\dumps\\d3d11probe-%lu.dmp",
            (unsigned long)GetCurrentProcessId());
   HANDLE file = CreateFileA(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
   if (file == INVALID_HANDLE_VALUE) {
      fprintf(stderr, "CRASH: dump create failed path=\"%s\" gle=%lu\n", path, GetLastError());
      return;
   }
   MINIDUMP_EXCEPTION_INFORMATION info;
   info.ThreadId = GetCurrentThreadId();
   info.ExceptionPointers = ep;
   info.ClientPointers = FALSE;
   /* 保留线程栈与栈引用的内存页，不把整个进程地址空间写进转储。 */
   const MINIDUMP_TYPE type = (MINIDUMP_TYPE)(MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory);
   BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, type, &info, NULL, NULL);
   DWORD gle = ok ? ERROR_SUCCESS : GetLastError();
   CloseHandle(file);
   if (ok) {
      fprintf(stderr, "CRASH: dump written to %s\n", path);
   } else {
      fprintf(stderr, "CRASH: dump write failed path=\"%s\" gle=%lu\n", path, gle);
   }
}

static volatile int *volatile g_null_ptr;

static __declspec(noinline) void
selftest_null_write(void)
{
   *g_null_ptr = 1;
}

static LONG WINAPI
crash_filter(EXCEPTION_POINTERS *ep)
{
   fflush(stdout);
   fprintf(stderr, "\nCRASH: exception 0x%08lx during step '%s'\n",
           (unsigned long)ep->ExceptionRecord->ExceptionCode, g_step);
   print_crash_address(ep->ExceptionRecord);
   write_crash_dump(ep);
   fprintf(stderr, "RESULT pass=? fail=? exit=crash fl=? adapter=\"%s\"\n", g_adapter);
   fflush(stderr);
   return EXCEPTION_EXECUTE_HANDLER;
}

static void
on_abort(int sig)
{
   (void)sig;
   fflush(stdout);
   fprintf(stderr, "\nABORT: abort() during step '%s' (Mesa assert / unreachable?)\nRESULT pass=? fail=? exit=%d fl=? adapter=\"%s\"\n",
           g_step, EXIT_ABORT, g_adapter);
   fflush(stderr);
   _exit(EXIT_ABORT);
}

static DWORD WINAPI
watchdog(LPVOID p)
{
   (void)p;
   Sleep(g_timeout_ms);
   fflush(stdout);
   fprintf(stderr, "\nTIMEOUT: no result after %u ms (stuck in step '%s'?)\nRESULT pass=? fail=? exit=%d fl=none adapter=\"%s\"\n",
           g_timeout_ms, g_step, EXIT_TIMEOUT, g_adapter);
   fflush(stderr);
   /* 主线程可能停在 D3D 用户态驱动里（-hang），因此不执行 DLL 卸载与 atexit 处理 */
   TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
   return 0;
}

/* ---- 计时与步骤（vkgfx/wgltri 同款格式） ----------------------------------------------------------- */
static LARGE_INTEGER g_qpf, g_qpc0;
static double g_step_t0;

static double
now_ms(void)
{
   LARGE_INTEGER c;
   QueryPerformanceCounter(&c);
   return (double)(c.QuadPart - g_qpc0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

static void
step_begin(const char *name)
{
   g_step = name;
   g_step_t0 = now_ms();
   printf("[%10.3f ms] %-34s", g_step_t0, name);
   /* 分步行要在这一步开始时就能被别的进程读到：脚本把标准输出重定向到文件，等某一步的行出现后才做
    * 下一件事（例如在这一步的画面期间截屏）。重定向到文件时 C 运行库按 4096 字节整块缓冲，这一行又不带
    * 换行，不在这里写出，整份输出不足一块的模式要到进程退出才落盘。 */
   fflush(stdout);
}

static void
step_ok(void)
{
   printf(" ok  %9.3f ms\n", now_ms() - g_step_t0);
}

static void
step_fail(const char *msg)
{
   printf(" FAILED\nERROR: %s (step '%s')\n", msg, g_step);
}

static void
result(int code, const char *fl)
{
   probe_umd_report("d3d");
   printf("RESULT pass=%d fail=%d exit=%d fl=%s adapter=\"%s\"\n", g_pass, g_fail, code, fl, g_adapter);
}

static void
count(int ok, const char *name)
{
   if (ok) {
      ++g_pass;
      printf("TEST %-14s PASS\n", name);
   } else {
      ++g_fail;
      printf("TEST %-14s FAIL\n", name);
   }
}

/* 着色器编译失败（d3dcompiler_47.dll 缺失或编译失败）的项既不算对也不算错 */
static void
count_skip(const char *name)
{
   printf("TEST %-14s SKIP\n", name);
}

/* ---- 画三角 / 采样 / 拷贝判据项与 -hang 的公共件 ---------------------------------------------------- */

/* FL 10_0 = shader model 4.0 ，target 用 vs_4_0 / ps_4_0
 * 。VS 用 SV_VertexID 出全屏三角（id 0/1/2 → NDC (-1,-1)/(3,-1)/(-1,3)），
 * 不绑顶点缓冲；uv 给 ps_tex 用（(0,0) 在左上）。 */
#define HLSL_VO "struct VO { float4 p : SV_Position; float2 uv : TEXCOORD0; };\n"
#define HLSL_VS_FULL HLSL_VO                                                                                         \
   "VO vs_full(uint id : SV_VertexID) { VO o; float2 v = float2(id == 1 ? 3.0f : -1.0f, id == 2 ? 3.0f : -1.0f);\n" \
   "  o.p = float4(v, 0.0f, 1.0f); o.uv = float2(v.x * 0.5f + 0.5f, 0.5f - v.y * 0.5f); return o; }\n"
#define HLSL_VS_VB HLSL_VO                                                                                           \
   "VO vs_vb(float2 pos : POSITION) { VO o; o.p = float4(pos, 0.0f, 1.0f); o.uv = float2(0.0f, 0.0f); return o; }\n"
#define HLSL_CB "cbuffer cb : register(b0) { float4 color; uint4 misc; };\n"
#define HLSL_PS_COLOR HLSL_CB "float4 ps_color(float4 p : SV_Position) : SV_Target { return color; }\n"
#define HLSL_PS_TEX "Texture2D tex : register(t0); SamplerState samp : register(s0);\n" HLSL_VO                       \
   "float4 ps_tex(VO i) : SV_Target { return tex.Sample(samp, i.uv); }\n"
/* -hang：循环上界取自常量缓冲（misc.x 写入 0xFFFFFFFF），acc.x 累加进输出颜色——返回值依赖
 * 循环次数，编译器不能把它当死代码删掉；[loop] 禁止展开。 */
#define HLSL_PS_HANG HLSL_CB "float4 ps_hang(float4 p : SV_Position) : SV_Target { float4 acc = color;\n"             \
   "  [loop] for (uint k = 0; k < misc.x; k++) { acc.x = acc.x + 1e-30f; } return acc; }\n"

typedef struct {
   ID3D11Device *dev;
   ID3D11DeviceContext *ctx;
   ID3D11Texture2D *rt;       /* 64×64 B8G8R8A8 DEFAULT+RT */
   ID3D11RenderTargetView *rtv;
   ID3D11RasterizerState *rs; /* CULL_NONE：三角绕序不进判据 */
   ID3D11Buffer *cb;          /* 32 B DYNAMIC：float4 color + uint4 misc（hang 循环上界） */
   ID3D11VertexShader *vs_full, *vs_vb;
   ID3D11PixelShader *ps_color, *ps_tex, *ps_hang;
   ID3DBlob *vs_vb_code;      /* 输入布局要 VS 原始字节码，blob 留到 kit_free */
} kit_t;

/* D3DCompile 从 d3dcompiler_47.dll 动态取（只 LoadLibraryA 一次，不 FreeLibrary；不链导入库，
 * 导入表不出现该 DLL ）。取不到 / 编译失败
 * 返回 NULL，错误 blob 的头一截打出来。 */
static ID3DBlob *
compile_hlsl(const char *src, const char *entry, const char *sm)
{
   typedef HRESULT(WINAPI *PFN_D3DCOMPILE)(LPCVOID, SIZE_T, LPCSTR, const void *, void *, LPCSTR, LPCSTR, UINT,
                                           UINT, ID3DBlob **, ID3DBlob **);
   static PFN_D3DCOMPILE dc;
   static int tried;
   if (!tried) {
      HMODULE mod = LoadLibraryA("d3dcompiler_47.dll");
      tried = 1;
      if (mod) {
         dc = (PFN_D3DCOMPILE)(void *)(uintptr_t)GetProcAddress(mod, "D3DCompile");
      }
   }
   ID3DBlob *code = NULL, *err = NULL;
   if (!dc || FAILED(dc(src, strlen(src), NULL, NULL, NULL, entry, sm, 0, 0, &code, &err))) {
      if (err) {
         char eb[200];
         size_t n = err->lpVtbl->GetBufferSize(err);
         if (n > sizeof(eb) - 1) {
            n = sizeof(eb) - 1;
         }
         memcpy(eb, err->lpVtbl->GetBufferPointer(err), n);
         eb[n] = 0;
         printf("    D3DCompile(%s, %s) failed: %s\n", entry, sm, eb);
         err->lpVtbl->Release(err);
      } else {
         printf("    no D3DCompile: d3dcompiler_47.dll not loadable\n");
      }
      if (code) {
         code->lpVtbl->Release(code);
      }
      return NULL;
   }
   return code;
}

/* 任一通道差超容差（got / want 都按目标纹理的内存序） */
static int
px_bad(const unsigned char *got, const unsigned char *want)
{
   for (int ch = 0; ch < 4; ch++) {
      int d = (int)got[ch] - (int)want[ch];
      if (d < -CHECK_TOL || d > CHECK_TOL) {
         return 1;
      }
   }
   return 0;
}

/* 首个坏像素取证：坐标、got/want、读回的行首 4 像素原值 */
static void
bad_px(const char *item, unsigned x, unsigned y, const unsigned char *got, const unsigned char *want,
       const unsigned char *img)
{
   printf("\n    %s: first bad px(%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u; px0..3 =", item, x, y, got[0], got[1],
          got[2], got[3], want[0], want[1], want[2], want[3]);
   for (int i = 0; i < 4; i++) {
      printf(" %02x%02x%02x%02x", img[4 * i], img[4 * i + 1], img[4 * i + 2], img[4 * i + 3]);
   }
   printf("\n");
}

/* 纹理 → 临时 staging（CopyResource）→ Map(READ)：整张拷进紧凑缓冲（4 B/像素，通道序原样），
 * 失败返回 NULL。clear_readback / 各新项 / hang_recover 的读回都走这里。 */
static unsigned char *
snap_rgba(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, unsigned *w_out, unsigned *h_out)
{
   D3D11_TEXTURE2D_DESC td;
   tex->lpVtbl->GetDesc(tex, &td);
   *w_out = td.Width;
   *h_out = td.Height;
   D3D11_TEXTURE2D_DESC sd = td;
   sd.Usage = D3D11_USAGE_STAGING;
   sd.BindFlags = 0;
   sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   sd.MiscFlags = 0;
   ID3D11Texture2D *stg = NULL;
   unsigned char *img = NULL;
   const char *what = "CreateTexture2D (staging)"; /* 失败时记录哪一步 + HRESULT */
   HRESULT hr = dev->lpVtbl->CreateTexture2D(dev, &sd, NULL, &stg);
   if (SUCCEEDED(hr) && stg != NULL) {
      D3D11_MAPPED_SUBRESOURCE m;
      memset(&m, 0, sizeof(m));
      ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
      what = "Map (staging, READ)";
      hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
      if (SUCCEEDED(hr) && m.pData != NULL) {
         img = malloc((size_t)td.Width * td.Height * 4);
         if (img != NULL) {
            for (unsigned y = 0; y < td.Height; y++) {
               memcpy(img + (size_t)y * td.Width * 4, (unsigned char *)m.pData + (size_t)y * m.RowPitch,
                      (size_t)td.Width * 4);
            }
         }
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
      }
      stg->lpVtbl->Release(stg);
   }
   if (img == NULL) {
      printf("\n    readback: %s failed, hr=0x%08lx", what, (unsigned long)hr);
   }
   return img;
}

/* clear_readback（判据项）与 hang_recover（重运行一遍）共用：建 64×64 RT → Clear 成
 * RGBA(0x20,0x40,0x80,0xFF) → staging 读回逐像素比对。返回判据结果，count 由调用方出。 */
static int
run_clear_readback(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   step_begin("clear + staging readback");
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = RT_SIZE;
   td.Height = RT_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   ID3D11Texture2D *rt = NULL;
   int ok = SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &rt)) && rt != NULL;
   ID3D11RenderTargetView *rtv = NULL;
   if (!ok) {
      step_fail("CreateTexture2D (render target) failed");
   }
   if (ok) {
      D3D11_RENDER_TARGET_VIEW_DESC rv;
      memset(&rv, 0, sizeof(rv));
      rv.Format = td.Format;
      rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
      ok = SUCCEEDED(dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)rt, &rv, &rtv)) && rtv != NULL;
      if (!ok) {
         step_fail("CreateRenderTargetView failed");
      }
   }
   if (ok) {
      const float rgba[4] = { CLR_R / 255.0f, CLR_G / 255.0f, CLR_B / 255.0f, CLR_A / 255.0f };
      ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, rgba);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(dev, ctx, rt, &w, &h);
      ok = img != NULL;
      if (!ok) {
         step_fail("staging readback (CopyResource / Map) failed");
      } else {
         const unsigned char want[4] = { CLR_B, CLR_G, CLR_R, CLR_A };
         for (unsigned y = 0; y < h && ok; y++) {
            for (unsigned x = 0; x < w; x++) {
               if (px_bad(img + (size_t)(y * w + x) * 4, want)) {
                  bad_px("clear_readback", x, y, img + (size_t)(y * w + x) * 4, want, img);
                  ok = 0;
                  break;
               }
            }
         }
         if (ok) {
            printf("\n    %ux%u B8G8R8A8 clear+readback: all pixels B,G,R,A = %u,%u,%u,%u\n", RT_SIZE, RT_SIZE,
                   CLR_B, CLR_G, CLR_R, CLR_A);
         }
         free(img);
      }
   }
   if (ok) {
      step_ok();
   }
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (rt) {
      rt->lpVtbl->Release(rt);
   }
   return ok;
}

/* RT / RTV / CULL_NONE 光栅态 / 32 B DYNAMIC CB + 5 个着色器。返回 -1 = 资源或 Create*Shader 失败；
 * 0 = 资源好但着色器没编出来（SKIP 用，原因已在 compile_hlsl 里打过）；1 = 全好。 */
static int
kit_ready_hr(kit_t *k, ID3D11Device *dev, ID3D11DeviceContext *ctx, HRESULT *failure_hr)
{
   HRESULT call_hr = S_OK;
   if (failure_hr != NULL) {
      *failure_hr = S_OK;
   }
   memset(k, 0, sizeof(*k));
   k->dev = dev;
   k->ctx = ctx;
   step_begin("draw kit (rt/cb/shaders)");
   D3D11_TEXTURE2D_DESC td;
   D3D11_BUFFER_DESC bd;
   D3D11_RASTERIZER_DESC rd;
   memset(&td, 0, sizeof(td));
   memset(&bd, 0, sizeof(bd));
   memset(&rd, 0, sizeof(rd));
   td.Width = RT_SIZE;
   td.Height = RT_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   call_hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &k->rt);
   if (FAILED(call_hr) || k->rt == NULL) {
      if (failure_hr != NULL) {
         *failure_hr = FAILED(call_hr) ? call_hr : E_FAIL;
      }
      return -1;
   }
   D3D11_RENDER_TARGET_VIEW_DESC rv;
   memset(&rv, 0, sizeof(rv));
   rv.Format = td.Format;
   rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
   call_hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)k->rt, &rv, &k->rtv);
   if (FAILED(call_hr) || k->rtv == NULL) {
      if (failure_hr != NULL) {
         *failure_hr = FAILED(call_hr) ? call_hr : E_FAIL;
      }
      return -1;
   }
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   call_hr = dev->lpVtbl->CreateRasterizerState(dev, &rd, &k->rs);
   if (FAILED(call_hr) || k->rs == NULL) {
      if (failure_hr != NULL) {
         *failure_hr = FAILED(call_hr) ? call_hr : E_FAIL;
      }
      return -1;
   }
   bd.ByteWidth = 32; /* cbuffer cb { float4 color; uint4 misc; }，16 对齐 */
   bd.Usage = D3D11_USAGE_DYNAMIC;
   bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
   bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
   call_hr = dev->lpVtbl->CreateBuffer(dev, &bd, NULL, &k->cb);
   if (FAILED(call_hr) || k->cb == NULL) {
      if (failure_hr != NULL) {
         *failure_hr = FAILED(call_hr) ? call_hr : E_FAIL;
      }
      return -1;
   }
   ID3DBlob *b[5] = { NULL, NULL, NULL, NULL, NULL };
   const struct {
      const char *src, *entry, *sm;
   } sh[5] = {
      { HLSL_VS_FULL, "vs_full", "vs_4_0" },  { HLSL_VS_VB, "vs_vb", "vs_4_0" },
      { HLSL_PS_COLOR, "ps_color", "ps_4_0" }, { HLSL_PS_TEX, "ps_tex", "ps_4_0" },
      { HLSL_PS_HANG, "ps_hang", "ps_4_0" },
   };
   for (int i = 0; i < 5; i++) {
      b[i] = compile_hlsl(sh[i].src, sh[i].entry, sh[i].sm);
      if (b[i] == NULL) {
         if (failure_hr != NULL) {
            *failure_hr = E_FAIL;
         }
         break;
      }
   }
   int ok = b[4] != NULL;
   if (ok) {
      /* Create*Shader 走运行时 + D3D 用户态驱动（DXBC→TGSI），失败是被测对象的错 → 返回 -1 判 FAIL，
       * 不能当"没编译器"SKIP（否则 RESULT 可能 fail=0 exit=0） */
#define BLOB(i) b[i]->lpVtbl->GetBufferPointer(b[i]), b[i]->lpVtbl->GetBufferSize(b[i])
      HRESULT hr[5];
      hr[0] = dev->lpVtbl->CreateVertexShader(dev, BLOB(0), NULL, &k->vs_full);
      hr[1] = dev->lpVtbl->CreateVertexShader(dev, BLOB(1), NULL, &k->vs_vb);
      hr[2] = dev->lpVtbl->CreatePixelShader(dev, BLOB(2), NULL, &k->ps_color);
      hr[3] = dev->lpVtbl->CreatePixelShader(dev, BLOB(3), NULL, &k->ps_tex);
      hr[4] = dev->lpVtbl->CreatePixelShader(dev, BLOB(4), NULL, &k->ps_hang);
#undef BLOB
      const void *obj[5] = { k->vs_full, k->vs_vb, k->ps_color, k->ps_tex, k->ps_hang };
      for (int i = 0; i < 5; i++) {
         if (FAILED(hr[i]) || obj[i] == NULL) {
            printf("\n    Create%sShader(%s) failed: hr=0x%08lx", i < 2 ? "Vertex" : "Pixel", sh[i].entry,
                   (unsigned long)hr[i]);
            ok = -1;
            if (failure_hr != NULL && *failure_hr == S_OK) {
               *failure_hr = FAILED(hr[i]) ? hr[i] : E_FAIL;
            }
         }
      }
      k->vs_vb_code = b[1]; /* 输入布局要原始字节码，留到 kit_free */
      b[1] = NULL;
   }
   for (int i = 0; i < 5; i++) { /* 部分编译失败时前面编好的 blob 也放掉 */
      if (b[i] != NULL) {
         b[i]->lpVtbl->Release(b[i]);
      }
   }
   if (ok < 0) {
      return -1;
   }
   if (!ok) {
      if (failure_hr != NULL && *failure_hr == S_OK) {
         *failure_hr = E_FAIL;
      }
      printf("    shader items SKIP (see above)\n");
   }
   step_ok();
   return ok;
}

static int
kit_ready(kit_t *k, ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   return kit_ready_hr(k, dev, ctx, NULL);
}

static void
kit_free(kit_t *k)
{
#define REL(o) do { if ((o) != NULL) (o)->lpVtbl->Release(o); } while (0)
   REL(k->ps_hang);
   REL(k->ps_tex);
   REL(k->ps_color);
   REL(k->vs_vb);
   REL(k->vs_full); /* -hang 时旧设备的子对象必须放干净 */
   REL(k->vs_vb_code);
   REL(k->cb);
   REL(k->rs);
   REL(k->rtv);
   REL(k->rt);
#undef REL
}

/* DYNAMIC 常量缓冲：每次画前 Map(WRITE_DISCARD) 写 color(float4) + misc(uint4 的 .x) */
static int
cb_write(kit_t *k, float r, float g, float b, float a, uint32_t misc)
{
   D3D11_MAPPED_SUBRESOURCE m;
   memset(&m, 0, sizeof(m));
   if (FAILED(k->ctx->lpVtbl->Map(k->ctx, (ID3D11Resource *)k->cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)) ||
       m.pData == NULL) {
      return 0;
   }
   float *f = (float *)m.pData;
   f[0] = r;
   f[1] = g;
   f[2] = b;
   f[3] = a;
   ((uint32_t *)m.pData)[4] = misc;
   k->ctx->lpVtbl->Unmap(k->ctx, (ID3D11Resource *)k->cb, 0);
   return 1;
}

/* 画全屏三角的公共状态（先清黑，外部要清屏色再自己 Clear）：RT + 视口 + CULL_NONE + 拓扑 +
 * 解绑输入布局 / 顶点缓冲（SV_VertexID 路径）+ 指定 VS/PS + 常量缓冲。 */
static void
kit_bind(kit_t *k, ID3D11VertexShader *vs, ID3D11PixelShader *ps)
{
   const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)RT_SIZE, (float)RT_SIZE, 0.0f, 1.0f };
   k->ctx->lpVtbl->ClearRenderTargetView(k->ctx, k->rtv, black);
   k->ctx->lpVtbl->OMSetRenderTargets(k->ctx, 1, &k->rtv, NULL);
   k->ctx->lpVtbl->RSSetViewports(k->ctx, 1, &vp);
   k->ctx->lpVtbl->RSSetState(k->ctx, k->rs);
   k->ctx->lpVtbl->IASetPrimitiveTopology(k->ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   k->ctx->lpVtbl->IASetInputLayout(k->ctx, NULL);
   k->ctx->lpVtbl->IASetVertexBuffers(k->ctx, 0, 0, NULL, NULL, NULL);
   k->ctx->lpVtbl->VSSetShader(k->ctx, vs, NULL, 0);
   k->ctx->lpVtbl->PSSetShader(k->ctx, ps, NULL, 0);
   k->ctx->lpVtbl->PSSetConstantBuffers(k->ctx, 0, 1, &k->cb);
}

/* upload_sample / copy_region / staging_upload 共用的 16 色图案（R,G,B,A 内存序，逐 texel 可区分） */
static void
pat16(unsigned char p[16][4])
{
   for (int i = 0; i < 16; i++) {
      p[i][0] = (unsigned char)(17 * i);
      p[i][1] = (unsigned char)(255 - 17 * i);
      p[i][2] = (unsigned char)(73 * i + 7);
      p[i][3] = 0xFF;
   }
}

/* draw_solid：SV_VertexID 全屏三角 + DYNAMIC 常量缓冲颜色，整张 RT 比对 */
static void
test_draw_solid(kit_t *k)
{
   step_begin("draw_solid");
   const unsigned char want[4] = { 0x30, 0x90, 0xE0, 0xFF }; /* B,G,R,A（PS 里 R=0xE0,G=0x90,B=0x30） */
   int ok = cb_write(k, 0xE0 / 255.0f, 0x90 / 255.0f, 0x30 / 255.0f, 1.0f, 0);
   if (!ok) {
      step_fail("Map (constant buffer, WRITE_DISCARD) failed");
   } else {
      kit_bind(k, k->vs_full, k->ps_color);
      k->ctx->lpVtbl->Draw(k->ctx, 3, 0);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(k->dev, k->ctx, k->rt, &w, &h);
      ok = img != NULL;
      if (!ok) {
         step_fail("staging readback (CopyResource / Map) failed");
      } else {
         for (unsigned y = 0; y < h && ok; y++) {
            for (unsigned x = 0; x < w; x++) {
               if (px_bad(img + (size_t)(y * w + x) * 4, want)) {
                  bad_px("draw_solid", x, y, img + (size_t)(y * w + x) * 4, want, img);
                  ok = 0;
                  break;
               }
            }
         }
         free(img);
      }
   }
   if (ok) {
      step_ok();
   }
   count(ok, "draw_solid");
}

/* vb_draw：DYNAMIC 顶点缓冲 + 输入布局；NDC (-0.6,-0.6)/(0.6,-0.6)/(-0.6,0.6) 的直角三角只盖
 * RT 中间一块（像素 [12.3,50.7]² 的 px≤py 半区）。判内 4 点三角色、外 4 点清屏色；采样点离每条
 * 边 ≥ 2 px，绕开光栅的顶左规则。 */
static void
test_vb_draw(kit_t *k)
{
   step_begin("vb_draw");
   const unsigned char tri[4] = { 0x20, 0x70, 0xD0, 0xFF };   /* B,G,R,A */
   const unsigned char clr[4] = { CLR_B, CLR_G, CLR_R, CLR_A };
   static const unsigned inside[4][2] = { { 20, 28 }, { 24, 32 }, { 16, 40 }, { 32, 44 } };
   static const unsigned outside[4][2] = { { 44, 28 }, { 6, 30 }, { 30, 56 }, { 60, 60 } };
   D3D11_BUFFER_DESC bd;
   memset(&bd, 0, sizeof(bd));
   bd.Usage = D3D11_USAGE_DYNAMIC;
   bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
   bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
   bd.ByteWidth = 3 * 8;
   ID3D11Buffer *vb = NULL;
   ID3D11InputLayout *layout = NULL;
   int ok = SUCCEEDED(k->dev->lpVtbl->CreateBuffer(k->dev, &bd, NULL, &vb)) && vb != NULL;
   if (!ok) {
      step_fail("CreateBuffer (dynamic vertex buffer) failed");
   }
   if (ok) {
      D3D11_INPUT_ELEMENT_DESC ie;
      memset(&ie, 0, sizeof(ie));
      ie.SemanticName = "POSITION";
      ie.Format = DXGI_FORMAT_R32G32_FLOAT;
      ie.InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
      ok = SUCCEEDED(k->dev->lpVtbl->CreateInputLayout(k->dev, &ie, 1, k->vs_vb_code->lpVtbl->GetBufferPointer(
                                                           k->vs_vb_code),
                                                       k->vs_vb_code->lpVtbl->GetBufferSize(k->vs_vb_code),
                                                       &layout)) &&
           layout != NULL;
      if (!ok) {
         step_fail("CreateInputLayout failed");
      }
   }
   if (ok) {
      D3D11_MAPPED_SUBRESOURCE m;
      memset(&m, 0, sizeof(m));
      ok = SUCCEEDED(k->ctx->lpVtbl->Map(k->ctx, (ID3D11Resource *)vb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m)) &&
           m.pData != NULL;
      if (!ok) {
         step_fail("Map (vertex buffer, WRITE_DISCARD) failed");
      } else {
         float *v = (float *)m.pData;
         v[0] = -0.6f;
         v[1] = -0.6f;
         v[2] = 0.6f;
         v[3] = -0.6f;
         v[4] = -0.6f;
         v[5] = 0.6f;
         k->ctx->lpVtbl->Unmap(k->ctx, (ID3D11Resource *)vb, 0);
      }
   }
   if (ok) {
      ok = cb_write(k, 0xD0 / 255.0f, 0x70 / 255.0f, 0x20 / 255.0f, 1.0f, 0);
      if (!ok) {
         step_fail("Map (constant buffer, WRITE_DISCARD) failed");
      }
   }
   if (ok) {
      kit_bind(k, k->vs_vb, k->ps_color);
      const float rgbc[4] = { CLR_R / 255.0f, CLR_G / 255.0f, CLR_B / 255.0f, CLR_A / 255.0f };
      k->ctx->lpVtbl->ClearRenderTargetView(k->ctx, k->rtv, rgbc); /* 清成清屏色，"没画上"看得出来 */
      UINT stride = 8, off = 0;
      k->ctx->lpVtbl->IASetInputLayout(k->ctx, layout);
      k->ctx->lpVtbl->IASetVertexBuffers(k->ctx, 0, 1, &vb, &stride, &off);
      k->ctx->lpVtbl->Draw(k->ctx, 3, 0);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(k->dev, k->ctx, k->rt, &w, &h);
      ok = img != NULL;
      if (!ok) {
         step_fail("staging readback (CopyResource / Map) failed");
      } else {
         for (int g = 0; g < 2 && ok; g++) {
            const unsigned(*pts)[2] = g == 0 ? inside : outside;
            const unsigned char *want = g == 0 ? tri : clr;
            for (int i = 0; i < 4 && ok; i++) {
               unsigned x = pts[i][0], y = pts[i][1];
               if (px_bad(img + (size_t)(y * w + x) * 4, want)) {
                  bad_px(g == 0 ? "vb_draw inside" : "vb_draw outside", x, y, img + (size_t)(y * w + x) * 4, want,
                         img);
                  ok = 0;
               }
            }
         }
         free(img);
      }
   }
   if (ok) {
      step_ok();
   }
   if (layout) {
      layout->lpVtbl->Release(layout);
   }
   if (vb) {
      vb->lpVtbl->Release(vb);
   }
   count(ok, "vb_draw");
}

/* upload_sample：4×4 R8G8B8A8（DEFAULT）UpdateSubresource 图案 → SRV + 点采样 → 全屏采样画；
 * 判 16 个纹素块（16×16 px）的中心像素。点采样 + UNORM 往返应逐字节精确，容差仍留 ±1。 */
static void
test_upload_sample(kit_t *k)
{
   step_begin("upload_sample");
   unsigned char pat[16][4];
   pat16(pat);
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = 4;
   td.Height = 4;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
   ID3D11Texture2D *tex = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11SamplerState *samp = NULL;
   int ok = SUCCEEDED(k->dev->lpVtbl->CreateTexture2D(k->dev, &td, NULL, &tex)) && tex != NULL;
   if (!ok) {
      step_fail("CreateTexture2D (4x4 R8G8B8A8) failed");
   }
   if (ok) { /* SrcRowPitch = 4 texel × 4 B = 16  */
      k->ctx->lpVtbl->UpdateSubresource(k->ctx, (ID3D11Resource *)tex, 0, NULL, pat, 16, 0);
      D3D11_SHADER_RESOURCE_VIEW_DESC sv;
      memset(&sv, 0, sizeof(sv));
      sv.Format = td.Format;
      sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
      sv.Texture2D.MostDetailedMip = 0;
      sv.Texture2D.MipLevels = 1;
      HRESULT hr = k->dev->lpVtbl->CreateShaderResourceView(k->dev, (ID3D11Resource *)tex, &sv, &srv);
      ok = SUCCEEDED(hr) && srv != NULL;
      if (!ok) {
         char msg[96];
         snprintf(msg, sizeof(msg), "CreateShaderResourceView failed (hr=0x%08lx)", (unsigned long)hr);
         step_fail(msg);
      }
      D3D11_SAMPLER_DESC sd;
      memset(&sd, 0, sizeof(sd));
      sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
      sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
      sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
      sd.MaxLOD = D3D11_FLOAT32_MAX;
      hr = k->dev->lpVtbl->CreateSamplerState(k->dev, &sd, &samp);
      int samp_ok = SUCCEEDED(hr) && samp != NULL;
      if (!samp_ok) {
         char msg[96];
         snprintf(msg, sizeof(msg), "CreateSamplerState failed (hr=0x%08lx)", (unsigned long)hr);
         step_fail(msg);
      }
      ok = ok && samp_ok;
   }
   if (ok) {
      kit_bind(k, k->vs_full, k->ps_tex);
      k->ctx->lpVtbl->PSSetShaderResources(k->ctx, 0, 1, &srv);
      k->ctx->lpVtbl->PSSetSamplers(k->ctx, 0, 1, &samp);
      k->ctx->lpVtbl->Draw(k->ctx, 3, 0);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(k->dev, k->ctx, k->rt, &w, &h);
      ok = img != NULL;
      if (!ok) {
         step_fail("staging readback (CopyResource / Map) failed");
      } else {
         for (unsigned j = 0; j < 4 && ok; j++) {
            for (unsigned i = 0; i < 4 && ok; i++) {
               const unsigned char want[4] = { pat[j * 4 + i][2], pat[j * 4 + i][1], pat[j * 4 + i][0],
                                               pat[j * 4 + i][3] }; /* RT 是 B,G,R,A 序 */
               unsigned x = 16 * i + 8, y = 16 * j + 8;             /* 块中心 */
               if (px_bad(img + (size_t)(y * w + x) * 4, want)) {
                  bad_px("upload_sample", x, y, img + (size_t)(y * w + x) * 4, want, img);
                  ok = 0;
               }
            }
         }
         free(img);
      }
   }
   if (ok) {
      step_ok();
   }
   if (samp) {
      samp->lpVtbl->Release(samp);
   }
   if (srv) {
      srv->lpVtbl->Release(srv);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   count(ok, "upload_sample");
}

/* copy_region：4×4 图案 CopySubresourceRegion 到 8×8 底色纹理的 (2,1)（texel 单位 ）；判拷入区 4×4 与区外底色。不走渲染管线，无 DLL 依赖。 */
static void
test_copy_region(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   step_begin("copy_region");
   unsigned char pat[16][4];
   const unsigned char bg[4] = { 0xC0, 0x30, 0x50, 0x77 }; /* R,G,B,A；与 16 色全不等 */
   unsigned char bgbuf[8 * 8 * 4];
   pat16(pat);
   for (int i = 0; i < 8 * 8; i++) {
      memcpy(bgbuf + 4 * i, bg, 4);
   }
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Height = 4;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   D3D11_SUBRESOURCE_DATA id;
   memset(&id, 0, sizeof(id));
   id.SysMemPitch = 16;
   ID3D11Texture2D *src = NULL, *dst = NULL;
   td.Width = 4;
   id.pSysMem = pat;
   int ok = SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &td, &id, &src)) && src != NULL;
   if (!ok) {
      step_fail("CreateTexture2D (4x4 source) failed");
   }
   if (ok) {
      td.Width = 8;
      td.Height = 8;
      id.pSysMem = bgbuf;
      id.SysMemPitch = 32;
      ok = SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &td, &id, &dst)) && dst != NULL;
      if (!ok) {
         step_fail("CreateTexture2D (8x8 destination) failed");
      }
   }
   if (ok) {
      ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)dst, 0, 2, 1, 0, (ID3D11Resource *)src, 0, NULL);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(dev, ctx, dst, &w, &h);
      ok = img != NULL;
      if (!ok) {
         step_fail("staging readback (CopyResource / Map) failed");
      } else {
         for (unsigned y = 0; y < h && ok; y++) {
            for (unsigned x = 0; x < w && ok; x++) {
               const unsigned char *want = (x >= 2 && x < 6 && y >= 1 && y < 5) ? pat[(y - 1) * 4 + (x - 2)] : bg;
               if (px_bad(img + (size_t)(y * w + x) * 4, want)) {
                  bad_px("copy_region", x, y, img + (size_t)(y * w + x) * 4, want, img);
                  ok = 0;
               }
            }
         }
         free(img);
      }
   }
   if (ok) {
      step_ok();
   }
   if (dst) {
      dst->lpVtbl->Release(dst);
   }
   if (src) {
      src->lpVtbl->Release(src);
   }
   count(ok, "copy_region");
}

/* staging_upload：staging Map(WRITE) 写图案 → CopyResource 到 DEFAULT → 再 CopyResource 到
 * 另一张 staging（snap_rgba 里现建）Map(READ) 读回比对。不走渲染管线，无 DLL 依赖。 */
static void
test_staging_upload(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   step_begin("staging_upload");
   unsigned char pat[16][4];
   pat16(pat);
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = 4;
   td.Height = 4;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_STAGING;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
   ID3D11Texture2D *a = NULL, *d = NULL;
   int ok = SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &a)) && a != NULL;
   if (!ok) {
      step_fail("CreateTexture2D (staging, CPU write) failed");
   }
   if (ok) {
      D3D11_MAPPED_SUBRESOURCE m;
      memset(&m, 0, sizeof(m));
      ok = SUCCEEDED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)a, 0, D3D11_MAP_WRITE, 0, &m)) && m.pData != NULL;
      if (!ok) {
         step_fail("Map (staging, WRITE) failed");
      } else {
         for (unsigned y = 0; y < 4; y++) { /* 每行 4 texel = 16 B */
            memcpy((unsigned char *)m.pData + (size_t)y * m.RowPitch, pat + y * 4, 16);
         }
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)a, 0);
      }
   }
   if (ok) {
      td.Usage = D3D11_USAGE_DEFAULT;
      td.CPUAccessFlags = 0;
      ok = SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &d)) && d != NULL;
      if (!ok) {
         step_fail("CreateTexture2D (DEFAULT) failed");
      } else {
         ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)d, (ID3D11Resource *)a);
      }
   }
   if (ok) {
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(dev, ctx, d, &w, &h);
      ok = img != NULL;
      if (!ok) {
         step_fail("staging readback (CopyResource / Map) failed");
      } else {
         for (unsigned y = 0; y < h && ok; y++) {
            for (unsigned x = 0; x < w && ok; x++) {
               if (px_bad(img + (size_t)(y * w + x) * 4, pat[y * 4 + x])) {
                  bad_px("staging_upload", x, y, img + (size_t)(y * w + x) * 4, pat[y * 4 + x], img);
                  ok = 0;
               }
            }
         }
         free(img);
      }
   }
   if (ok) {
      step_ok();
   }
   if (d) {
      d->lpVtbl->Release(d);
   }
   if (a) {
      a->lpVtbl->Release(a);
   }
   count(ok, "staging_upload");
}

/* draw_solid / vb_draw / upload_sample / copy_region / staging_upload 的编排（clear_readback 之后） */
static void
run_draw_tests(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   kit_t k;
   int ks = kit_ready(&k, dev, ctx);
   if (ks < 0) {
      step_fail("CreateTexture2D / RTV / rasterizer / constant buffer / Create*Shader failed");
      count(0, "draw_solid");
      count(0, "vb_draw");
      count(0, "upload_sample");
   } else if (ks == 0) {
      count_skip("draw_solid");
      count_skip("vb_draw");
      count_skip("upload_sample");
   } else {
      test_draw_solid(&k);
      test_vb_draw(&k);
      test_upload_sample(&k);
   }
   test_copy_region(dev, ctx);
   test_staging_upload(dev, ctx);
   kit_free(&k);
}

/* -hang 与 -winhang 共用的判定：挂死之后设备的移除原因是这三种之一才算按预期被移除
 * [SDK: shared/winerror.h 的 DXGI_ERROR_DEVICE_HUNG / DXGI_ERROR_DEVICE_RESET / DXGI_ERROR_DEVICE_REMOVED] */
static int
removed_by_hang(HRESULT rr)
{
   return rr == DXGI_ERROR_DEVICE_HUNG || rr == DXGI_ERROR_DEVICE_RESET || rr == DXGI_ERROR_DEVICE_REMOVED;
}

/* GetDeviceRemovedReason 返回值的名字，只用于日志行 */
static const char *
removed_reason_name(HRESULT rr)
{
   switch (rr) {
   case S_OK:
      return "S_OK, not removed";
   case DXGI_ERROR_DEVICE_HUNG:
      return "DXGI_ERROR_DEVICE_HUNG";
   case DXGI_ERROR_DEVICE_RESET:
      return "DXGI_ERROR_DEVICE_RESET";
   case DXGI_ERROR_DEVICE_REMOVED:
      return "DXGI_ERROR_DEVICE_REMOVED";
   case DXGI_ERROR_DRIVER_INTERNAL_ERROR:
      return "DXGI_ERROR_DRIVER_INTERNAL_ERROR";
   case DXGI_ERROR_INVALID_CALL:
      return "DXGI_ERROR_INVALID_CALL";
   default:
      return "other";
   }
}

/* -hang（设备丢失判据；电脑上禁止运行——会让本机显卡 TDR）：挂死 PS 画 + EVENT → Flush → hang_alloc（
 * 新建 DYNAMIC 顶点缓冲 + Map(WRITE_DISCARD)，单独计时）→ staging 拷贝 → 限时轮询 GetDeviceRemovedReason
 * （可能值见 ；每轮清屏 + Flush、EVENT GetData、Map(DO_NOT_WAIT)），
 * 然后同适配器重建 FL 10_0 设备重运行 clear_readback。内部释放旧 dev/ctx 并置 NULL。 */
static void
run_hang(IDXGIAdapter1 *ad, ID3D11Device **pdev, ID3D11DeviceContext **pctx)
{
   kit_t k;
   int ks = kit_ready(&k, *pdev, *pctx);
   if (ks <= 0) {
      printf("NOTE: -hang needs the shader kit (%s); hang items SKIP\n",
             ks < 0 ? "resource / shader creation failed" : "no D3DCompile");
      count_skip("hang_alloc");
      count_skip("hang_removed");
      count_skip("hang_recover");
      kit_free(&k);
      return;
   }
   step_begin("hang draw + Flush");
   int ok = cb_write(&k, 0.5f, 0.5f, 0.5f, 1.0f, 0xFFFFFFFFu);
   if (!ok) {
      step_fail("Map (constant buffer, WRITE_DISCARD) failed");
   }
   kit_bind(&k, k.vs_full, k.ps_hang);
   k.ctx->lpVtbl->Draw(k.ctx, 3, 0);
   /* EVENT 查询 + 轮询里每轮一次小提交。设备丢失的检查点仅有"新提交失败"（Flush）或"EVENT
    * fence 等到 -ENODEV"（QueryGetData）时置 reset_status，仅轮询 Map 判不到丢失。 */
   D3D11_QUERY_DESC qd = { D3D11_QUERY_EVENT, 0 };
   ID3D11Query *q = NULL;
   if (SUCCEEDED(k.dev->lpVtbl->CreateQuery(k.dev, &qd, &q)) && q != NULL) {
      k.ctx->lpVtbl->End(k.ctx, (ID3D11Asynchronous *)q);
   }
   k.ctx->lpVtbl->Flush(k.ctx);
   if (ok) {
      step_ok();
   }
   /* 挂死后新建 BO 的计时步：D3D 用户态驱动的 vm_bind 不再在 CPU 上等分页栅栏
    *（仅记点、提交时在 GPU 侧等），挂死时建 DYNAMIC 缓冲应毫秒级返回。等分页包被挂死批挡住的
    * 实现会一直等到 TDR 放行（约 2 s 以上）。
    * CreateBuffer / Map 返回错误同样判 FAIL（带 hr）；API 成功但用时不少于 500 ms 判 FAIL 并打印用时。 */
   step_begin("hang_alloc (dynamic VB create+map)");
   D3D11_BUFFER_DESC hbd;
   memset(&hbd, 0, sizeof(hbd));
   hbd.ByteWidth = 64 * 1024;
   hbd.Usage = D3D11_USAGE_DYNAMIC;
   hbd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
   hbd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
   ID3D11Buffer *hvb = NULL;
   HRESULT ahr = k.dev->lpVtbl->CreateBuffer(k.dev, &hbd, NULL, &hvb);
   const double c_ms = now_ms() - g_step_t0; /* 拆开 create / map，判断慢在哪一半 */
   int aok = SUCCEEDED(ahr) && hvb != NULL;
   if (aok) {
      D3D11_MAPPED_SUBRESOURCE ham;
      memset(&ham, 0, sizeof(ham));
      ahr = k.ctx->lpVtbl->Map(k.ctx, (ID3D11Resource *)hvb, 0, D3D11_MAP_WRITE_DISCARD, 0, &ham);
      aok = SUCCEEDED(ahr);
      if (aok) {
         for (unsigned i = 0; i < 16; i++) /* 写首 64 B，内容不参与判据 */
            ((unsigned *)ham.pData)[i] = 0xC0DE0000u + i;
         k.ctx->lpVtbl->Unmap(k.ctx, (ID3D11Resource *)hvb, 0);
      }
   }
   const double a_ms = now_ms() - g_step_t0;
   if (!aok) {
      step_fail("CreateBuffer / Map (dynamic vertex buffer) failed");
      printf("    hr=0x%08lx\n", (unsigned long)ahr);
   } else {
      step_ok();
   }
   /* 每次都打拆分用时（API 回错时也打——旧 UMD 可能等到 TDR 后才回错，只看 hr 判不出等了多久） */
   printf("    hang_alloc took %.3f ms (create %.3f ms, map+unmap %.3f ms)%s\n", a_ms, c_ms, a_ms - c_ms,
          aok && a_ms >= 500.0 ? " >= 500 ms threshold" : "");
   count(aok && a_ms < 500.0, "hang_alloc");
   if (hvb) {
      hvb->lpVtbl->Release(hvb);
   }
   /* staging 拷贝排在挂死 draw 后面。板上 panfrost 的 CopyResource 是 CPU 拷（util_resource_copy_region：
    * 映射源 = flush_writer + bo_wait），这一步就会等 GPU：耗时 ≈ TDR 放行时间；停止响应由看门狗报本步名。 */
   step_begin("hang CopyResource -> staging");
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = RT_SIZE;
   td.Height = RT_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_STAGING;
   td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   ID3D11Texture2D *hstg = NULL;
   HRESULT hr = k.dev->lpVtbl->CreateTexture2D(k.dev, &td, NULL, &hstg);
   if (SUCCEEDED(hr) && hstg != NULL) {
      k.ctx->lpVtbl->CopyResource(k.ctx, (ID3D11Resource *)hstg, (ID3D11Resource *)k.rt);
   }
   step_ok();
   if (hstg == NULL) {
      printf("    NOTE: staging for Map probe not created (hr=0x%08lx), polling removal only\n", (unsigned long)hr);
   }
   HRESULT rr = S_OK;
   UINT n_still = 0, n_ready = 0, n_err = 0, q_done = 0, q_wait = 0, q_err = 0;
   const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   const double t0 = now_ms();
   g_step = "hang poll (clear+Flush / GetData / Map)"; /* 看门狗报卡在哪 */
   while (rr == S_OK && now_ms() - t0 < (double)g_hang_to_ms) { /* 墙钟限时（单轮可能被 UMD 阻塞） */
      Sleep(200);
      k.ctx->lpVtbl->ClearRenderTargetView(k.ctx, k.rtv, zero); /* 小提交：丢失后提交失败 → Flush 检查点 */
      k.ctx->lpVtbl->Flush(k.ctx);
      if (q != NULL) {
         BOOL done = FALSE;
         HRESULT qr = k.ctx->lpVtbl->GetData(k.ctx, (ID3D11Asynchronous *)q, &done, sizeof(done), 0);
         if (qr == S_OK) {
            q_done++;
         } else if (qr == S_FALSE) {
            q_wait++;
         } else {
            q_err++;
         }
      }
      rr = k.dev->lpVtbl->GetDeviceRemovedReason(k.dev);
      if (rr != S_OK || hstg == NULL) {
         continue;
      }
      D3D11_MAPPED_SUBRESOURCE m;
      memset(&m, 0, sizeof(m));
      HRESULT mr = k.ctx->lpVtbl->Map(k.ctx, (ID3D11Resource *)hstg, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT,
                                      &m);
      if (mr == DXGI_ERROR_WAS_STILL_DRAWING) {
         n_still++;
      } else if (SUCCEEDED(mr)) {
         n_ready++;
         k.ctx->lpVtbl->Unmap(k.ctx, (ID3D11Resource *)hstg, 0);
      } else {
         n_err++; /* 设备丢失后 Map 多半回 DXGI_ERROR_DEVICE_REMOVED */
      }
   }
   printf("    poll %.0f ms: GetDeviceRemovedReason=0x%08lx; EVENT GetData: done=%u pending=%u err=%u; "
          "Map(DO_NOT_WAIT): still-drawing=%u ready=%u err=%u\n",
          now_ms() - t0, (unsigned long)rr, q_done, q_wait, q_err, n_still, n_ready, n_err);
   count(removed_by_hang(rr), "hang_removed");
   if (q) {
      q->lpVtbl->Release(q);
   }
   if (hstg) {
      hstg->lpVtbl->Release(hstg);
   }
   g_step = "hang: release old device";
   kit_free(&k);
   (*pctx)->lpVtbl->Release(*pctx);
   *pctx = NULL;
   (*pdev)->lpVtbl->Release(*pdev);
   *pdev = NULL;

   step_begin("hang_recover (recreate FL 10_0)");
   const D3D_FEATURE_LEVEL fl10 = D3D_FEATURE_LEVEL_10_0;
   ID3D11Device *nd = NULL;
   ID3D11DeviceContext *nc = NULL;
   D3D_FEATURE_LEVEL got = 0;
   hr = D3D11CreateDevice((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fl10, 1, D3D11_SDK_VERSION, &nd,
                          &got, &nc);
   int rec = SUCCEEDED(hr) && nd != NULL;
   if (!rec) {
      step_fail("D3D11CreateDevice (FL 10_0) on the same adapter failed");
      printf("    hr=0x%08lx\n", (unsigned long)hr);
   } else {
      rec = run_clear_readback(nd, nc); /* 内部有 step / 读回明细，count 由本函数出 */
   }
   count(rec, "hang_recover");
   if (nc) {
      nc->lpVtbl->Release(nc);
   }
   if (nd) {
      nd->lpVtbl->Release(nd);
   }
}

/* Description（WCHAR）转 UTF-8；失败给 "?" */
static void
wdesc_to_utf8(const WCHAR *in, char *out, size_t outsz)
{
   int n = WideCharToMultiByte(CP_UTF8, 0, in, -1, out, (int)outsz, NULL, NULL);
   if (n <= 0) {
      snprintf(out, outsz, "?");
   }
}

/* 不区分大小写的子串（Description 里挑 RK3588） */
static int
ci_contains(const char *hay, const char *needle)
{
   size_t nl = strlen(needle);
   if (nl == 0) {
      return 1;
   }
   for (; *hay; ++hay) {
      size_t i = 0;
      while (i < nl && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) {
         ++i;
      }
      if (i == nl) {
         return 1;
      }
   }
   return 0;
}

static const char *
fl_name(D3D_FEATURE_LEVEL fl)
{
   switch ((int)fl) {
   case D3D_FEATURE_LEVEL_12_2: return "12_2"; /* -appsel 与 DXGI 缓存解码用；其余模式仅会遇到下面 4 个 */
   case D3D_FEATURE_LEVEL_12_1: return "12_1";
   case D3D_FEATURE_LEVEL_12_0: return "12_0";
   case D3D_FEATURE_LEVEL_11_1: return "11_1";
   case D3D_FEATURE_LEVEL_11_0: return "11_0";
   case D3D_FEATURE_LEVEL_10_1: return "10_1";
   case D3D_FEATURE_LEVEL_10_0: return "10_0";
   case D3D_FEATURE_LEVEL_9_3: return "9_3";
   case D3D_FEATURE_LEVEL_9_2: return "9_2";
   case D3D_FEATURE_LEVEL_9_1: return "9_1";
   default: return "?";
   }
}

/* ---- -share：双进程共享纹理 ------------------------------------------------------------------------- */

/* 四象限图样（B,G,R,A 内存序；任两象限至少一个通道差 ≥ 0x20，±1 容差下不可混）：
 * Q1（左上）= 整张 Clear 的清屏色；Q2/Q3/Q4 = 三块 32×32 纯色（init data 建的 DEFAULT）拷入。 */
static const unsigned char sh_quad[4][4] = {
   { CLR_B, CLR_G, CLR_R, CLR_A }, /* Q1 左上：清屏色 */
   { 0xF0, 0x10, 0x60, 0xFF },     /* Q2 右上 */
   { 0x30, 0xB0, 0x10, 0xFF },     /* Q3 左下 */
   { 0x00, 0x50, 0xE0, 0xFF },     /* Q4 右下 */
};

/* share 两项的判据行：PASS 仅报名字；FAIL 带 step=（具体 API）与 hr= */
static void
count_share(int ok, const char *name, const char *step, HRESULT hr)
{
   if (ok) {
      ++g_pass;
      printf("TEST %-14s PASS\n", name);
   } else {
      ++g_fail;
      printf("TEST %-14s FAIL step=%s hr=0x%08lx\n", name, step, (unsigned long)hr);
   }
}

/* 四象限逐像素比对（±1 容差同现有口径；象限按宽高对半分）。父进程自校验与子进程比对共用；
 * 返回 1 全对，否则记第一个坏像素的位置与 got/want。 */
static int
share_compare(const unsigned char *img, unsigned w, unsigned h, unsigned *bx, unsigned *by,
              const unsigned char **bgot, const unsigned char **bwant)
{
   for (unsigned y = 0; y < h; y++) {
      for (unsigned x = 0; x < w; x++) {
         const unsigned char *want = sh_quad[(x >= w / 2 ? 1u : 0u) + (y >= h / 2 ? 2u : 0u)];
         const unsigned char *got = img + (size_t)(y * w + x) * 4;
         if (px_bad(got, want)) {
            *bx = x;
            *by = y;
            *bgot = got;
            *bwant = want;
            return 0;
         }
      }
   }
   return 1;
}

/* 父进程侧图样：共享纹理上建 RTV → 整张 Clear 成 Q1 色 → 三块 32×32 纯色纹理（CreateTexture2D 的
 * init data）分别 CopySubresourceRegion 进 Q2/Q3/Q4。不走着色器（板上硬件档的 Draw 现状会崩溃）。 */
static int
draw_quadrants(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const char **step, HRESULT *phr)
{
   D3D11_RENDER_TARGET_VIEW_DESC rv;
   memset(&rv, 0, sizeof(rv));
   rv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
   ID3D11RenderTargetView *rtv = NULL;
   HRESULT hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)tex, &rv, &rtv);
   if (FAILED(hr) || rtv == NULL) {
      *step = "create_rtv";
      *phr = hr;
      return 0;
   }
   const float q1[4] = { CLR_R / 255.0f, CLR_G / 255.0f, CLR_B / 255.0f, CLR_A / 255.0f };
   ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, q1);
   static const unsigned dstxy[3][2] = { { 32, 0 }, { 0, 32 }, { 32, 32 } };
   unsigned char solid[32 * 32 * 4]; /* init data 要覆盖全部 32 行（SysMemPitch = 128） */
   for (int q = 1; q <= 3; q++) {
      for (int i = 0; i < 32 * 32; i++) {
         memcpy(solid + 4 * i, sh_quad[q], 4);
      }
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = 32;
      td.Height = 32;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      D3D11_SUBRESOURCE_DATA id;
      memset(&id, 0, sizeof(id));
      id.pSysMem = solid;
      id.SysMemPitch = 32 * 4;
      ID3D11Texture2D *sol = NULL;
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, &id, &sol);
      if (FAILED(hr) || sol == NULL) {
         *step = "create_texture_32";
         *phr = hr;
         rtv->lpVtbl->Release(rtv);
         return 0;
      }
      ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)tex, 0, dstxy[q - 1][0], dstxy[q - 1][1], 0,
                                         (ID3D11Resource *)sol, 0, NULL);
      sol->lpVtbl->Release(sol);
   }
   rtv->lpVtbl->Release(rtv);
   return 1;
}

/* 等 GPU 把图样做完再交句柄：优先 EVENT 查询（End → Flush → 轮询 GetData，≤5 s）；建不成查询 / 出错 /
 * 超时退回 staging 读回（Map 阻塞到拷贝完；不比对，只当同步用）。打开方看不到创建方的读写点，交句柄
 * 前必须等完。 */
static int
wait_gpu_done(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const char **how)
{
   D3D11_QUERY_DESC qd;
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_EVENT;
   ID3D11Query *q = NULL;
   if (SUCCEEDED(dev->lpVtbl->CreateQuery(dev, &qd, &q)) && q != NULL) {
      ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)q);
      ctx->lpVtbl->Flush(ctx);
      const double t0 = now_ms();
      for (;;) {
         BOOL done = FALSE;
         HRESULT hr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)q, &done, sizeof(done), 0);
         if (hr == S_OK) {
            q->lpVtbl->Release(q);
            *how = "EVENT query";
            return 1;
         }
         if (hr != S_FALSE || now_ms() - t0 > 5000.0) {
            break; /* 查询出错 / 超时：退回 staging 读回 */
         }
         Sleep(2);
      }
      q->lpVtbl->Release(q);
   }
   unsigned w = 0, h = 0;
   unsigned char *img = snap_rgba(dev, ctx, tex, &w, &h);
   const int ok = img != NULL;
   free(img);
   *how = "staging readback";
   return ok;
}

/* 非阻塞收子进程管道：只读 PeekNamedPipe 报出的可读字节，不阻塞在 ReadFile 上（子进程被杀后若还卡在内核
 * 里、写端没关，阻塞读会把父进程拖到看门狗）；一直读空，子进程不会因管道满（缺省约 4 KB）写阻塞而被误判
 * 超时。out 装不下时丢开头、留尾巴（关键行是子进程最后一行），丢掉的字节数累加进 *dropped。
 * 要求 outsz > sizeof(buf)。 */
static void
drain_child_pipe(HANDLE rd, char *out, size_t outsz, size_t *len, size_t *dropped)
{
   char buf[1024];
   DWORD avail = 0, n = 0;
   while (PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail > 0 &&
          ReadFile(rd, buf, avail < sizeof(buf) ? avail : (DWORD)sizeof(buf), &n, NULL) && n > 0) {
      if (n > outsz - 1 - *len) {
         size_t drop = *len + n - (outsz - 1);
         memmove(out, out + drop, *len - drop);
         *len -= drop;
         *dropped += drop;
      }
      memcpy(out + *len, buf, n);
      *len += n;
   }
   out[*len] = 0;
}

/* 起子进程并限时收割（看门狗口径照 -hang / vkswap）：stdout/stderr 接匿名管道，等待期间边等边收；卡住
 * TerminateProcess（退出码 4）并置 *timed_out。限时 = g_child_to_ms，且不超过父进程看门狗的剩余预算（留
 * 7 s 给杀进程后的 5 s 等待与收尾）——两个子进程都卡满时 TEST 行仍打得出来。
 * 只让子进程继承管道写端与 NT 项的共享句柄（PROC_THREAD_ATTRIBUTE_HANDLE_LIST），父进程别的可继承句柄
 * （如 x8-run 重定向的 stdout 文件）不带过去。旧式句柄是全局的、经命令行传值；NT 句柄靠继承保值（继承来
 * 的句柄值与父进程相同）。返回 0 = 子进程已启动、退出码在 *code（可能是 0xC0000005 之类 NTSTATUS）；
 * 返回 -1 = 管道或进程起不来、*gle 给原因。崩溃码转 int 为负，不能当作 spawn_child 失败。
 * 命令行 = 本 exe + args；quiet=1 时不打印 "child pid=…" 行；quiet=2 为老化模式逐行转交输出。
 * spawn_share_child 仅拼参数。 */
static const char *reprint_child(const char *out, const char *keypfx);

static int
spawn_child(const char *args, HANDLE inherit_nt, char *out, size_t outsz, DWORD *code, int *timed_out, DWORD *gle,
            int quiet)
{
   HANDLE rd = NULL, wr = NULL, inh[2];
   LPPROC_THREAD_ATTRIBUTE_LIST al = NULL;
   SIZE_T asz = 0;
   int al_ok = 0;
   char exe[MAX_PATH] = "d3d11probe.exe";
   char cmd[MAX_PATH + 340];
   STARTUPINFOEXA si;
   PROCESS_INFORMATION pi;
   DWORD deadline = g_child_to_ms;
   double left, t0;
   size_t len = 0, dropped = 0, printed = 0;

   *timed_out = 0;
   *code = (DWORD)-1;
   out[0] = 0;
   memset(&si, 0, sizeof(si));
   memset(&pi, 0, sizeof(pi));
   if (!CreatePipe(&rd, &wr, NULL, 0) || !SetHandleInformation(wr, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT)) {
      goto fail;
   }
   InitializeProcThreadAttributeList(NULL, 1, 0, &asz); /* 只取大小（按约定回 FALSE） */
   al = (LPPROC_THREAD_ATTRIBUTE_LIST)malloc(asz);
   if (al == NULL || !InitializeProcThreadAttributeList(al, 1, 0, &asz)) {
      goto fail;
   }
   al_ok = 1;
   inh[0] = wr;
   inh[1] = inherit_nt;
   if (!UpdateProcThreadAttribute(al, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inh,
                                  (inherit_nt != NULL ? 2 : 1) * sizeof(HANDLE), NULL, NULL)) {
      goto fail;
   }
   GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe));
   snprintf(cmd, sizeof(cmd), "\"%s\" %s", exe, args);
   si.StartupInfo.cb = sizeof(si);
   si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
   si.StartupInfo.hStdOutput = wr;
   si.StartupInfo.hStdError = wr;
   si.lpAttributeList = al;
   if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &si.StartupInfo,
                       &pi)) {
      goto fail;
   }
   DeleteProcThreadAttributeList(al);
   free(al);
   CloseHandle(wr); /* 父进程的写端先关：子退出后管道才会断 */
   CloseHandle(pi.hThread);

   left = (double)g_timeout_ms - now_ms() - 7000.0;
   if (left < (double)deadline) {
      deadline = left > 1000.0 ? (DWORD)left : 1000;
   }
   t0 = now_ms();
   while (WaitForSingleObject(pi.hProcess, 10) == WAIT_TIMEOUT) {
      const size_t old_dropped = dropped;
      drain_child_pipe(rd, out, outsz, &len, &dropped);
      /* 老化模式持续转交完整行，避免驱动日志挤掉开头的 UTC 引用时刻；保留尾部供父进程判 TEST。 */
      if (quiet == 2) {
         const size_t lost = dropped - old_dropped;
         printed = printed > lost ? printed - lost : 0;
         const char *nl;
         while ((nl = strchr(out + printed, '\n')) != NULL) {
            size_t line_len = (size_t)(nl - out) - printed;
            if (line_len && out[printed + line_len - 1] == '\r') { --line_len; }
            if (line_len) { printf("    child: %.*s\n", (int)line_len, out + printed); }
            fflush(stdout);
            printed = (size_t)(nl - out) + 1;
         }
      }
      if (now_ms() - t0 > (double)deadline) {
         TerminateProcess(pi.hProcess, EXIT_TIMEOUT);
         WaitForSingleObject(pi.hProcess, 5000);
         *timed_out = 1;
         break;
      }
   }
   const size_t old_dropped = dropped;
   drain_child_pipe(rd, out, outsz, &len, &dropped); /* 子进程已退：剩下的都在管道里 */
   if (quiet == 2) {
      const size_t lost = dropped - old_dropped;
      printed = printed > lost ? printed - lost : 0;
      reprint_child(out + printed, "TEST ");
   }
   GetExitCodeProcess(pi.hProcess, code);
   if (!quiet) {
      printf("    child pid=%lu deadline=%u ms exit=0x%lx%s\n", (unsigned long)pi.dwProcessId, (unsigned)deadline,
             (unsigned long)*code, *timed_out ? " (terminated: past its deadline)" : "");
   }
   if (dropped) {
      printf("    child output: first %llu bytes dropped, last %llu kept\n", (unsigned long long)dropped,
             (unsigned long long)len);
   }
   CloseHandle(rd);
   CloseHandle(pi.hProcess);
   return 0;

fail:
   *gle = GetLastError();
   if (al_ok) {
      DeleteProcThreadAttributeList(al);
   }
   free(al);
   if (wr) {
      CloseHandle(wr);
   }
   if (rd) {
      CloseHandle(rd);
   }
   return -1;
}

static int
spawn_share_child(const char *kind, unsigned long long handle, HANDLE inherit_nt, const LUID *luid, char *out,
                  size_t outsz, DWORD *code, int *timed_out, DWORD *gle)
{
   char args[200];
   snprintf(args, sizeof(args), "-sharechild %s 0x%llx 0x%x:0x%x %u", kind, handle, (unsigned)(DWORD)luid->HighPart,
            (unsigned)(DWORD)luid->LowPart, g_share_loops);
   return spawn_child(args, inherit_nt, out, outsz, code, timed_out, gle, 0);
}

/* 子输出逐行 "    child: " 前缀转印（空行跳过）；回指向最后一条 key 前缀（SHARECHILD / SHAREXCHILD）
 * 关键行的指针（没有则 NULL） */
static const char *
reprint_child(const char *out, const char *keypfx)
{
   const size_t klen = strlen(keypfx);
   const char *key = NULL;
   const char *p = out;
   while (p != NULL && *p) {
      const char *nl = strchr(p, '\n');
      size_t len = nl ? (size_t)(nl - p) : strlen(p);
      if (len > 0 && p[len - 1] == '\r') {
         len--;
      }
      if (len > 0) {
         printf("    child: %.*s\n", (int)len, p);
         if (strncmp(p, keypfx, klen) == 0) {
            key = p;
         }
      }
      p = nl ? nl + 1 : NULL;
   }
   return key;
}

/* 在子进程关键行（SHARECHILD …，单行）里取 "<k>=值"（值到空格为止）；找不到回 def */
static void
share_kv(const char *line, const char *k, char *out, size_t outsz, const char *def)
{
   size_t kl = strlen(k);
   const char *p = line;
   while ((p = strstr(p, k)) != NULL) {
      if (p[kl] == '=') {
         p += kl + 1;
         size_t n = 0;
         while (p[n] && p[n] != ' ' && n < outsz - 1) {
            n++;
         }
         memcpy(out, p, n);
         out[n] = 0;
         return;
      }
      p += kl;
   }
   snprintf(out, outsz, "%s", def);
}

/* 一项共享判据（nt=0 旧式 / 1 NT 句柄）。任何一步失败走到清理、判 FAIL（step= 具体 API、hr=）；父进程
 * 是唯一写 stdout 的进程。 */
static void
run_share_item(ID3D11Device *dev, ID3D11DeviceContext *ctx, const LUID *luid, int nt)
{
   const char *name = nt ? "share_nt" : "share_legacy";
   const char *step = "create_texture";
   HRESULT hr = 0;
   ID3D11Texture2D *tex = NULL;
   HANDLE sh = NULL;
   int ok = 0;
   char steps[48]; /* 子进程关键行里的 step= 值；step 可能指向它，count_share 在 out: 才用，须在函数作用域 */

   step_begin(nt ? "share nt: texture + pattern" : "share legacy: texture + pattern");
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = RT_SIZE;
   td.Height = RT_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE; /* dwm 建共享渲染目标的用法：0x28 位 */
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | (nt ? D3D11_RESOURCE_MISC_SHARED_NTHANDLE : 0u);
   hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &tex);
   if (FAILED(hr) || tex == NULL) {
      step_fail("CreateTexture2D (shared render target) failed");
      printf("    hr=0x%08lx\n", (unsigned long)hr);
      goto out;
   }
   if (!draw_quadrants(dev, ctx, tex, &step, &hr)) {
      step_fail("pattern (RTV clear / 32x32 copies) failed");
      printf("    hr=0x%08lx\n", (unsigned long)hr);
      goto out;
   }
   step_ok();

   step_begin(nt ? "share nt: wait GPU done" : "share legacy: wait GPU done");
   const char *how = "?";
   if (!wait_gpu_done(dev, ctx, tex, &how)) {
      step = "wait_gpu";
      step_fail("waiting for the GPU (EVENT query / staging fallback) failed");
      goto out;
   }
   printf("    via %s\n", how);
   step_ok();

   /* 交句柄前父进程先自校验图样（板上判读用：父侧就错 = probe / UMD 图样路的问题；父侧对、子侧错 =
    * 共享路径的问题）。读回本身也再压一次"GPU 做完"。 */
   step_begin(nt ? "share nt: parent verify" : "share legacy: parent verify");
   {
      unsigned w = 0, h = 0, bx = 0, by = 0;
      const unsigned char *bgot = NULL, *bwant = NULL;
      unsigned char *img = snap_rgba(dev, ctx, tex, &w, &h);
      int pok = img != NULL && share_compare(img, w, h, &bx, &by, &bgot, &bwant);
      if (!pok) {
         step = "parent_verify";
         hr = 0;
         step_fail(img != NULL ? "parent-side pattern compare failed" : "parent-side readback failed");
         if (img != NULL) { /* bgot/bwant 指向 img 内部：先打再放 */
            printf("    first bad px(%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u\n", bx, by, bgot[0], bgot[1],
                   bgot[2], bgot[3], bwant[0], bwant[1], bwant[2], bwant[3]);
         }
         free(img);
         goto out;
      }
      free(img);
      printf("    %ux%u quadrants all match on the parent\n", w, h);
      step_ok();
   }

   if (!nt) {
      step_begin("share legacy: GetSharedHandle");
      IDXGIResource *res = NULL;
      hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&res);
      if (FAILED(hr) || res == NULL) {
         step = "qi_idxgiresource";
      } else {
         hr = res->lpVtbl->GetSharedHandle(res, &sh);
         res->lpVtbl->Release(res);
         step = "get_shared_handle";
      }
      if (FAILED(hr) || sh == NULL) {
         step_fail("IDXGIResource::GetSharedHandle failed");
         printf("    hr=0x%08lx handle=%p\n", (unsigned long)hr, sh);
         goto out;
      }
      printf("    legacy shared handle 0x%llx\n", (unsigned long long)(uintptr_t)sh);
      step_ok();
   } else {
      step_begin("share nt: CreateSharedHandle");
      IDXGIResource1 *res1 = NULL;
      hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&res1);
      if (FAILED(hr) || res1 == NULL) {
         step = "qi_idxgiresource1";
      } else {
         SECURITY_ATTRIBUTES sa; /* 可继承：CreateProcess(bInheritHandles=TRUE) 继承保值 */
         memset(&sa, 0, sizeof(sa));
         sa.nLength = sizeof(sa);
         sa.bInheritHandle = TRUE;
         hr = res1->lpVtbl->CreateSharedHandle(res1, &sa, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                               NULL, &sh);
         res1->lpVtbl->Release(res1);
         step = "create_shared_handle";
      }
      if (FAILED(hr) || sh == NULL) {
         step_fail("IDXGIResource1::CreateSharedHandle failed");
         printf("    hr=0x%08lx handle=%p\n", (unsigned long)hr, sh);
         goto out;
      }
      DWORD hfl = 0;
      GetHandleInformation(sh, &hfl);
      printf("    NT shared handle 0x%llx inherit=%lu\n", (unsigned long long)(uintptr_t)sh,
             (unsigned long)((hfl & HANDLE_FLAG_INHERIT) ? 1 : 0));
      step_ok();
   }

   step_begin(nt ? "share nt: child open + compare" : "share legacy: child open + compare");
   {
      char cout[4096];
      int timed_out = 0;
      DWORD gle = 0, code = 0;
      int rc = spawn_share_child(nt ? "nt" : "legacy", (unsigned long long)(uintptr_t)sh, nt ? sh : NULL, luid,
                                 cout, sizeof(cout), &code, &timed_out, &gle);
      const char *key = reprint_child(cout, "SHARECHILD ");
      if (rc < 0) {
         step = "spawn_child";
         hr = HRESULT_FROM_WIN32(gle);
         step_fail("CreatePipe / CreateProcess failed");
         printf("    gle=%lu\n", (unsigned long)gle);
      } else if (timed_out) {
         step = "child_timeout";
         hr = 0;
         step_fail("child past its deadline; terminated");
      } else if (code == 0 && key != NULL) {
         ok = 1;
         step_ok();
      } else {
         char keyline[256], hrs[24];
         const char *ks = "child_exit";
         unsigned long kvh = 0;
         if (key != NULL) {
            size_t kl = 0;
            while (key[kl] && key[kl] != '\n' && kl < sizeof(keyline) - 1) {
               keyline[kl] = key[kl];
               kl++;
            }
            keyline[kl] = 0;
            share_kv(keyline, "step", steps, sizeof(steps), "child_fail");
            share_kv(keyline, "hr", hrs, sizeof(hrs), "");
            ks = steps;
            kvh = hrs[0] ? strtoul(hrs, NULL, 16) : 0;
         }
         step = ks;
         /* 有关键行就沿用它的 hr=（0 也沿用，如 compare / open_adapter）；没有（崩溃 / abort）用退出码 */
         hr = key != NULL ? (HRESULT)kvh : (HRESULT)(code ? code : 1);
         step_fail(code == 1 ? "child chain failed (see child: lines)" : "child exited abnormally");
         printf("    child exit=0x%lx step=%s hr=0x%08lx\n", (unsigned long)code, ks, (unsigned long)hr);
      }
   }
out:
   count_share(ok, name, step, hr);
   if (nt && sh != NULL) {
      CloseHandle(sh); /* NT 句柄归调用方关；旧式全局句柄不是真句柄，不能 CloseHandle */
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
}

/* -share 的编排：先 legacy 后 nt（nt 被运行时拒不能挡住 legacy 的红基线），两项各自独立清理 */
static void
run_share(ID3D11Device *dev, ID3D11DeviceContext *ctx, const LUID *luid)
{
   run_share_item(dev, ctx, luid, 0);
   run_share_item(dev, ctx, luid, 1);
}

/* -sharechild（内部参数，由 -share 父进程起）：同一 LUID 适配器上自建设备（FL 11_1→10_0）→
 * OpenSharedResource（legacy）/ ID3D11Device1::OpenSharedResource1（nt，继承句柄保值）→ snap_rgba 读回
 * → 四象限逐像素比对。单行纪律：正常只打一条关键行 `SHARECHILD <kind> PASS|FAIL step=<步> hr=0x…`
 * （stdout 无缓冲，被 TerminateProcess 也保得住已写的行）；读回失败时 snap_rgba 的明细行先出。
 * 退出码 0 = PASS、1 = FAIL；父进程把关键行折进自己的 TEST 行。
 * loops（-share-loops 经命令行第 4 参传来）> 1 时把"打开 → 关闭"重复 loops 次，仅在最
 * 后一次做 staging 读回比对；每 100 次打一行 `SHARELOOP <kind> progress i/N`，某次打开失败即停、
 * FAIL 行带 iter=<第几次>。 */
static int
run_share_child(const char *kind, unsigned long long handle, const LUID *luid, unsigned loops)
{
   const int nt = strcmp(kind, "nt") == 0;
   const char *step = "open_adapter";
   const char *flname = "none";
   HRESULT hr = 0;
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   ID3D11Device1 *d1 = NULL;
   ID3D11Texture2D *tex = NULL;
   unsigned fail_iter = 0; /* 第几次打开失败（loops > 1 时进 FAIL 行） */
   unsigned bx = 0, by = 0;
   unsigned char bgot[4], bwant[4]; /* 拷出来的坏像素 got/want（img 释放后关键行还要用） */
   int cmp_bad = 0;
   int ok = 0;

   setvbuf(stdout, NULL, _IONBF, 0);
   g_step = "share_child";
   IDXGIFactory1 *factory = NULL;
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr) || factory == NULL) {
      goto done;
   }
   IDXGIAdapter1 *ad = NULL;
   for (int i = 0;; i++) {
      IDXGIAdapter1 *a = NULL;
      if (factory->lpVtbl->EnumAdapters1(factory, i, &a) != S_OK || a == NULL) {
         break;
      }
      DXGI_ADAPTER_DESC1 d;
      memset(&d, 0, sizeof(d));
      a->lpVtbl->GetDesc1(a, &d);
      if (d.AdapterLuid.HighPart == luid->HighPart && d.AdapterLuid.LowPart == luid->LowPart) {
         ad = a;
         break;
      }
      a->lpVtbl->Release(a);
   }
   if (ad == NULL) {
      hr = 0; /* 适配器没找到：没有可报的 HRESULT，照实记 0x0 */
      factory->lpVtbl->Release(factory);
      goto done;
   }
   const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                     D3D_FEATURE_LEVEL_10_0 };
   step = "create_device";
   D3D_FEATURE_LEVEL got = 0;
   for (int i = 0; i < 4; i++) {
      hr = D3D11CreateDevice((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fls[i], 1, D3D11_SDK_VERSION,
                             &dev, &got, &ctx);
      if (SUCCEEDED(hr) && dev != NULL) {
         break;
      }
      dev = NULL;
      ctx = NULL;
   }
   flname = dev != NULL ? fl_name(got) : "?";
   ad->lpVtbl->Release(ad);
   factory->lpVtbl->Release(factory);
   if (dev == NULL) {
      goto done;
   }

   if (nt) {
      step = "qi_device1";
      hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D11Device1, (void **)&d1);
      if (FAILED(hr) || d1 == NULL) {
         goto done;
      }
   }
   /* loops（-share-loops）> 1 时反复"打开 → 关闭"共享纹理，仅在最后一次
    * 做 staging 读回比对：借来 BO 的 VA 由运行时关打开侧句柄时回收，
    * 循环 1000 次打开后 AUTO_VA 映射不能失败。 */
   for (unsigned it = 1; it <= loops; it++) {
      step = nt ? "open_shared_resource1" : "open_shared_resource";
      if (nt) {
         hr = d1->lpVtbl->OpenSharedResource1(d1, (HANDLE)(uintptr_t)handle, &IID_ID3D11Texture2D,
                                              (void **)&tex);
      } else {
         hr = dev->lpVtbl->OpenSharedResource(dev, (HANDLE)(uintptr_t)handle, &IID_ID3D11Texture2D, (void **)&tex);
      }
      if (FAILED(hr) || tex == NULL) {
         fail_iter = it;
         goto done;
      }
      if (it == loops) {
         step = "readback";
         unsigned w = 0, h = 0;
         unsigned char *img = snap_rgba(dev, ctx, tex, &w, &h);
         if (img == NULL) {
            goto done;
         }
         step = "compare";
         ok = 1;
         {
            const unsigned char *g = NULL, *wv = NULL;
            if (!share_compare(img, w, h, &bx, &by, &g, &wv)) {
               ok = 0;
               cmp_bad = 1;
               memcpy(bgot, g, 4);
               memcpy(bwant, wv, 4);
            }
         }
         free(img);
      }
      /* 这一轮的"关闭"：下一轮重新打开 */
      tex->lpVtbl->Release(tex);
      tex = NULL;
      if (loops > 1) {
         /* D3D11 运行时推迟销毁（Release 后对象进延迟销毁队列，Flush 时才真正
          * 交给 DDI DestroyResource）——每轮 Flush 一次，让"关闭"真的落到 UMD 的
          * DestroyResource / 运行时关打开侧分配，循环才是一开一关，而不是开 N 个再一起关。 */
         ctx->lpVtbl->Flush(ctx);
      }
      if (loops > 1 && (it % 100) == 0) {
         printf("SHARELOOP %s progress %u/%u\n", nt ? "nt" : "legacy", it, loops);
      }
   }

done:
   if (ok) {
      printf("SHARECHILD %s PASS step=all hr=0x0 fl=%s\n", nt ? "nt" : "legacy", flname);
   } else if (cmp_bad) {
      printf("SHARECHILD %s FAIL step=compare hr=0x0 px(%u,%u) got=%u,%u,%u,%u want=%u,%u,%u,%u fl=%s\n",
             nt ? "nt" : "legacy", bx, by, bgot[0], bgot[1], bgot[2], bgot[3], bwant[0], bwant[1], bwant[2],
             bwant[3], flname);
   } else if (fail_iter > 0 && loops > 1) {
      printf("SHARECHILD %s FAIL step=%s hr=0x%08lx iter=%u fl=%s\n", nt ? "nt" : "legacy", step,
             (unsigned long)hr, fail_iter, flname);
   } else {
      printf("SHARECHILD %s FAIL step=%s hr=0x%08lx fl=%s\n", nt ? "nt" : "legacy", step, (unsigned long)hr,
             flname);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (d1) {
      d1->lpVtbl->Release(d1);
   }
   if (ctx) {
      ctx->lpVtbl->Release(ctx);
   }
   if (dev) {
      dev->lpVtbl->Release(dev);
   }
   return ok ? 0 : 1;
}

/* ---- -agedevict：同进程的非自有导入与显存压力，全部离屏 ------------------------------------------- */
#define AGED_DIM 1536u
#define AGED_BLOCK_BYTES (64ull * 1024 * 1024)
#define AGED_RELEASE(o) do { if (o) { (o)->lpVtbl->Release(o); (o) = NULL; } } while (0)

static double
aged_pressure(const DXGI_QUERY_VIDEO_MEMORY_INFO *m)
{
   return m->Budget ? (double)m->CurrentUsage / (double)m->Budget : 0.0;
}

static int
aged_uint(const char *option, const char *value, unsigned low, unsigned high, unsigned *out)
{
   char *end = NULL;
   const unsigned long n = strtoul(value, &end, 10);
   if (value[0] < '0' || value[0] > '9' || *end || n < low || n > high) {
      printf("ERROR: %s takes an integer %u..%u (got \"%s\")\n", option, low, high, value);
      return 0;
   }
   *out = (unsigned)n;
   return 1;
}

/* 与 pan_wddm_resid_grace_ms 同式：两项分别截成整数后相加，不用输出的三位小数反算。 */
static uint64_t
aged_grace(const DXGI_QUERY_VIDEO_MEMORY_INFO *m)
{
   double p = aged_pressure(m);
   if (!m->Budget || p <= 0.7) {
      return UINT64_MAX;
   }
   if (p > 1.0) {
      p = 1.0;
   }
   return (uint64_t)((60000.0 - 1000.0) * (1.0 - (p - 0.7) / (1.0 - 0.7))) + (uint64_t)1000;
}

static void
aged_utc(char text[16])
{
   FILETIME ft;
   SYSTEMTIME st;
   GetSystemTimePreciseAsFileTime(&ft);
   FileTimeToSystemTime(&ft, &st);
   snprintf(text, 16, "%02u:%02u:%02u.%03u", (unsigned)st.wHour, (unsigned)st.wMinute,
            (unsigned)st.wSecond, (unsigned)st.wMilliseconds);
}

static HRESULT
aged_device(IDXGIAdapter1 *ad, ID3D11Device **dev, ID3D11DeviceContext **ctx)
{
   const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                       D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
   HRESULT hr = E_FAIL;
   for (unsigned i = 0; i < sizeof(levels) / sizeof(levels[0]); ++i) {
      hr = D3D11CreateDevice((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &levels[i], 1,
                             D3D11_SDK_VERSION, dev, NULL, ctx);
      if (SUCCEEDED(hr)) {
         break;
      }
   }
   return hr;
}

static HRESULT
aged_texture(ID3D11Device *dev, unsigned dim, DXGI_FORMAT fmt, D3D11_USAGE usage, unsigned misc,
              ID3D11Texture2D **tex)
{
   D3D11_TEXTURE2D_DESC td = {0};
   td.Width = td.Height = dim;
   td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
   td.Format = fmt;
   td.Usage = usage;
   td.BindFlags = usage == D3D11_USAGE_STAGING ? 0 : D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
   td.CPUAccessFlags = usage == D3D11_USAGE_STAGING ? D3D11_CPU_ACCESS_READ : 0;
   td.MiscFlags = misc;
   return dev->lpVtbl->CreateTexture2D(dev, &td, NULL, tex);
}

/* 不退回另一种同步方式：本模式必须取得事件查询的实际 HRESULT。 */
static HRESULT
aged_sync(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   D3D11_QUERY_DESC qd = { D3D11_QUERY_EVENT, 0 };
   ID3D11Query *q = NULL;
   HRESULT hr = dev->lpVtbl->CreateQuery(dev, &qd, &q);
   if (FAILED(hr)) {
      return hr;
   }
   ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)q);
   ctx->lpVtbl->Flush(ctx);
   const double start = now_ms();
   do {
      BOOL done = FALSE;
      hr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)q, &done, sizeof(done), D3D11_ASYNC_GETDATA_DONOTFLUSH);
      if (hr != S_FALSE) {
         break;
      }
      Sleep(1);
   } while (now_ms() - start < 10000.0);
   q->lpVtbl->Release(q);
   return hr == S_FALSE ? HRESULT_FROM_WIN32(WAIT_TIMEOUT) : hr;
}

static void
aged_failure(const char *step, HRESULT hr, unsigned device, unsigned block, unsigned dim, DXGI_FORMAT fmt,
              const DXGI_QUERY_VIDEO_MEMORY_INFO *m)
{
   printf("TEST aged_import FAIL step=%s hr=0x%08lx device=%u block=%u width=%u height=%u format=%u "
          "usage=%llu budget=%llu\n", step, (unsigned long)hr, device, block, dim, dim, (unsigned)fmt,
          (unsigned long long)m->CurrentUsage, (unsigned long long)m->Budget);
}

static int
run_aged_child(unsigned long long handle, const LUID *luid)
{
   IDXGIFactory1 *factory = NULL;
   IDXGIAdapter1 *ad = NULL;
   IDXGIAdapter3 *ad3 = NULL;
   ID3D11Device *dev = NULL, *fill_dev[4] = {0};
   ID3D11DeviceContext *ctx = NULL, *fill_ctx[4] = {0};
   ID3D11Device1 *d1 = NULL;
   ID3D11Texture2D *tex = NULL, *copy = NULL, *stage = NULL, *tick = NULL, *hold[128] = {0};
   ID3D11RenderTargetView *tick_rtv = NULL, *fill_rtv = NULL;
   DXGI_QUERY_VIDEO_MEMORY_INFO mem = {0};
   const char *step = "factory";
   HRESULT hr;
   unsigned devices = 0, blocks = 0, device = 0, dim = AGED_DIM;
   DXGI_FORMAT fmt = DXGI_FORMAT_B8G8R8A8_UNORM;
   int ok = 0;
   char utc[16];
   setvbuf(stdout, NULL, _IONBF, 0);
   printf("aged child pid=%lu luid=0x%x:0x%x target=%u cap_mib=%u\n", GetCurrentProcessId(),
          (unsigned)luid->HighPart, (unsigned)luid->LowPart, g_aged_target, g_aged_mib);
#define AGED_TRY(s, call) do { step = (s); hr = (call); if (FAILED(hr)) { goto done; } } while (0)
   AGED_TRY("factory", CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory));
   for (unsigned i = 0;; ++i) {
      IDXGIAdapter1 *a = NULL;
      hr = factory->lpVtbl->EnumAdapters1(factory, i, &a);
      if (FAILED(hr)) {
         step = "adapter_luid";
         goto done;
      }
      DXGI_ADAPTER_DESC1 desc;
      hr = a->lpVtbl->GetDesc1(a, &desc);
      if (SUCCEEDED(hr) && desc.AdapterLuid.HighPart == luid->HighPart && desc.AdapterLuid.LowPart == luid->LowPart) {
         ad = a;
         break;
      }
      a->lpVtbl->Release(a);
   }
   AGED_TRY("adapter3", ad->lpVtbl->QueryInterface(ad, &IID_IDXGIAdapter3, (void **)&ad3));
   AGED_TRY("budget", ad3->lpVtbl->QueryVideoMemoryInfo(ad3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mem));
   AGED_TRY("device_A", aged_device(ad, &dev, &ctx));
   AGED_TRY("device1", dev->lpVtbl->QueryInterface(dev, &IID_ID3D11Device1, (void **)&d1));
   AGED_TRY("open_X", d1->lpVtbl->OpenSharedResource1(d1, (HANDLE)(uintptr_t)handle,
                                                    &IID_ID3D11Texture2D, (void **)&tex));
   AGED_TRY("copy_target", aged_texture(dev, dim, fmt, D3D11_USAGE_DEFAULT, 0, &copy));
   AGED_TRY("staging", aged_texture(dev, dim, fmt, D3D11_USAGE_STAGING, 0, &stage));
   dim = 64;
   AGED_TRY("tick_target", aged_texture(dev, 64, fmt, D3D11_USAGE_DEFAULT, 0, &tick));
   AGED_TRY("tick_rtv", dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)tick, NULL, &tick_rtv));
   dim = AGED_DIM;
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)tex);
   AGED_TRY("ref_event", aged_sync(dev, ctx));
   aged_utc(utc);
   printf("aged ref utc=%s device=A bytes=9437184\n", utc);

   dim = 4096;
   fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
   AGED_TRY("budget", ad3->lpVtbl->QueryVideoMemoryInfo(ad3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mem));
   while (blocks < g_aged_mib / 64 && (!mem.Budget || aged_pressure(&mem) < g_aged_target / 1000.0)) {
      /* 保留不足一块的预算，不为追到目标而主动越过预算；每个填充设备至多 32 块（2 GiB）。 */
      if (mem.Budget && (mem.CurrentUsage >= mem.Budget || mem.Budget - mem.CurrentUsage < AGED_BLOCK_BYTES)) {
         printf("aged fill stop reason=budget_headroom block=%u bytes=%llu usage=%llu budget=%llu\n", blocks,
                AGED_BLOCK_BYTES, (unsigned long long)mem.CurrentUsage, (unsigned long long)mem.Budget);
         break;
      }
      const unsigned index = blocks / 32;
      device = index + 1;
      if (!fill_dev[index]) {
         AGED_TRY("fill_device", aged_device(ad, &fill_dev[index], &fill_ctx[index]));
         ++devices;
         /* 建设备也会增加驱动自用量，回到循环顶部用新预算再核对是否能放下一块。 */
         AGED_TRY("budget", ad3->lpVtbl->QueryVideoMemoryInfo(ad3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mem));
         continue;
      }
      hr = aged_texture(fill_dev[index], dim, fmt, D3D11_USAGE_DEFAULT, 0, &hold[blocks]);
      if (FAILED(hr)) {
         /* 分配失败终止填充，仍做再次引用；压力达不到门槛按 SKIP，拒绝原因只会输出一次。 */
         printf("aged fill stop step=fill_texture hr=0x%08lx device=%u block=%u width=%u height=%u format=%u "
                "usage=%llu budget=%llu failures=1\n", (unsigned long)hr, device, blocks, dim, dim, (unsigned)fmt,
                (unsigned long long)mem.CurrentUsage, (unsigned long long)mem.Budget);
         break;
      }
      AGED_TRY("fill_rtv", fill_dev[index]->lpVtbl->CreateRenderTargetView(fill_dev[index],
                 (ID3D11Resource *)hold[blocks], NULL, &fill_rtv));
      const float color[4] = {0.25f, 0.5f, 0.75f, 1.0f};
      fill_ctx[index]->lpVtbl->ClearRenderTargetView(fill_ctx[index], fill_rtv, color);
      AGED_TRY("fill_event", aged_sync(fill_dev[index], fill_ctx[index]));
      AGED_RELEASE(fill_rtv);
      ++blocks;
      AGED_TRY("budget", ad3->lpVtbl->QueryVideoMemoryInfo(ad3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mem));
   }
   AGED_TRY("budget", ad3->lpVtbl->QueryVideoMemoryInfo(ad3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mem));
   printf("aged fill devices=%u blocks=%u bytes=%llu budget=%llu usage=%llu pressure=%.3f\n", devices, blocks,
          blocks * AGED_BLOCK_BYTES, (unsigned long long)mem.Budget, (unsigned long long)mem.CurrentUsage,
          aged_pressure(&mem));
   device = 0;
   dim = AGED_DIM;
   fmt = DXGI_FORMAT_B8G8R8A8_UNORM;
   if (aged_pressure(&mem) < 0.750) {
      printf("TEST aged_pressure SKIP reason=pressure_not_reached usage=%llu budget=%llu\n",
             (unsigned long long)mem.CurrentUsage, (unsigned long long)mem.Budget);
   } else {
      const uint64_t grace = aged_grace(&mem);
      const uint64_t wait = grace + 10000 < 70000 ? grace + 10000 : 70000;
      dim = 64;
      printf("aged wait grace_expect_ms=%llu wait_ms=%llu\n", (unsigned long long)grace, (unsigned long long)wait);
      const double start = now_ms();
      for (unsigned beat = 0; now_ms() - start < (double)wait; ++beat) {
         const double next = (beat + 1) * 250.0;
         const double remaining = next - (now_ms() - start);
         if (remaining > 0) {
            Sleep((DWORD)remaining);
         }
         /* A 的提交只引用自己建的 64×64 纹理，不能再次触碰 X。 */
         const float color[4] = {0.1f, 0.2f, 0.3f, 1.0f};
         ctx->lpVtbl->ClearRenderTargetView(ctx, tick_rtv, color);
         ctx->lpVtbl->Flush(ctx);
         AGED_TRY("tick_submit", dev->lpVtbl->GetDeviceRemovedReason(dev));
      }
      AGED_TRY("tick_event", aged_sync(dev, ctx));
      AGED_TRY("budget", ad3->lpVtbl->QueryVideoMemoryInfo(ad3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mem));
      printf("aged wait done usage=%llu pressure=%.3f\n", (unsigned long long)mem.CurrentUsage, aged_pressure(&mem));
      printf("TEST aged_pressure PASS\n");
   }
   dim = AGED_DIM;
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stage, (ID3D11Resource *)tex);
   AGED_TRY("reread_event", aged_sync(dev, ctx));
   D3D11_MAPPED_SUBRESOURCE map;
   AGED_TRY("reread_map", ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stage, 0, D3D11_MAP_READ, 0, &map));
   int bx = -1, by = -1;
   unsigned got = 0, want = 0;
   ok = 1;
   for (unsigned y = 0; y < AGED_DIM && ok; ++y) {
      for (unsigned x = 0; x < AGED_DIM; ++x) {
         const unsigned char *p = (const unsigned char *)map.pData + (size_t)y * map.RowPitch + x * 4;
         const unsigned char *expected = sh_quad[(x >= AGED_DIM / 2) + 2 * (y >= AGED_DIM / 2)];
         if (memcmp(p, expected, 4) != 0) {
            bx = (int)x; by = (int)y;
            memcpy(&got, p, 4); memcpy(&want, expected, 4);
            ok = 0;
            break;
         }
      }
   }
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stage, 0);
   aged_utc(utc);
   printf("aged reread utc=%s match=%d bad_x=%d bad_y=%d got=0x%08x want=0x%08x\n", utc, ok, bx, by, got, want);
   step = "reread_compare";
   hr = ok ? S_OK : E_FAIL;
done:
   if (ok) {
      printf("TEST aged_import PASS\n");
   } else {
      if (ad3) {
         /* 失败 HRESULT 保持原样，尽力补一份此刻的用量；查询失败保留最近有效样本。 */
         DXGI_QUERY_VIDEO_MEMORY_INFO latest = {0};
         const HRESULT sample = ad3->lpVtbl->QueryVideoMemoryInfo(ad3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &latest);
         if (SUCCEEDED(sample)) { mem = latest; }
      }
      aged_failure(step, hr, device, blocks, dim, fmt, &mem);
   }
   AGED_RELEASE(fill_rtv);
   for (unsigned i = 0; i < 128; ++i) { AGED_RELEASE(hold[i]); }
   for (unsigned i = 0; i < 4; ++i) {
      AGED_RELEASE(fill_ctx[i]); AGED_RELEASE(fill_dev[i]);
   }
   AGED_RELEASE(tick_rtv); AGED_RELEASE(tick); AGED_RELEASE(stage); AGED_RELEASE(copy); AGED_RELEASE(tex);
   AGED_RELEASE(d1); AGED_RELEASE(ctx); AGED_RELEASE(dev);
   AGED_RELEASE(ad3); AGED_RELEASE(ad); AGED_RELEASE(factory);
#undef AGED_TRY
   return ok ? EXIT_PASS : EXIT_FAIL;
}

static void
run_aged(ID3D11Device *dev, ID3D11DeviceContext *ctx, IDXGIAdapter1 *ad, const LUID *luid)
{
   ID3D11Texture2D *tex = NULL;
   IDXGIResource1 *resource = NULL;
   IDXGIAdapter3 *ad3 = NULL;
   HANDLE shared = NULL;
   DXGI_QUERY_VIDEO_MEMORY_INFO mem = {0};
   const char *step = "adapter3";
   HRESULT hr = ad->lpVtbl->QueryInterface(ad, &IID_IDXGIAdapter3, (void **)&ad3);
   unsigned char *pixels = NULL;
   char *output = NULL;
   if (FAILED(hr)) { goto done; }
   step = "budget";
   hr = ad3->lpVtbl->QueryVideoMemoryInfo(ad3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mem);
   if (FAILED(hr)) { goto done; }
   step = "create_X";
   hr = aged_texture(dev, AGED_DIM, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_USAGE_DEFAULT,
                      D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE, &tex);
   if (FAILED(hr)) { goto done; }
   step = "pattern";
   pixels = malloc((size_t)AGED_DIM * AGED_DIM * 4);
   hr = E_OUTOFMEMORY;
   if (!pixels) { goto done; }
   for (unsigned y = 0; y < AGED_DIM; ++y) {
      for (unsigned x = 0; x < AGED_DIM; ++x) {
         memcpy(pixels + ((size_t)y * AGED_DIM + x) * 4,
                sh_quad[(x >= AGED_DIM / 2) + 2 * (y >= AGED_DIM / 2)], 4);
      }
   }
   ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)tex, 0, NULL, pixels, AGED_DIM * 4, 0);
   step = "parent_event";
   hr = aged_sync(dev, ctx);
   if (FAILED(hr)) { goto done; }
   step = "shared_handle";
   hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&resource);
   if (FAILED(hr)) { goto done; }
   SECURITY_ATTRIBUTES sa = {sizeof(sa), NULL, TRUE};
   hr = resource->lpVtbl->CreateSharedHandle(resource, &sa, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                            NULL, &shared);
   if (FAILED(hr)) { goto done; }
   step = "child_output";
   output = malloc(65536);
   hr = E_OUTOFMEMORY;
   if (!output) { goto done; }
   char args[240];
   snprintf(args, sizeof(args), "-agedchild 0x%llx 0x%x:0x%x %u %u", (unsigned long long)(uintptr_t)shared,
            (unsigned)luid->HighPart, (unsigned)luid->LowPart, g_aged_target, g_aged_mib);
   DWORD code = 0, gle = 0;
   int timed_out = 0;
   step = "spawn";
   if (spawn_child(args, shared, output, 65536, &code, &timed_out, &gle, 2) < 0) {
      hr = HRESULT_FROM_WIN32(gle);
      goto done;
   }
   if (!timed_out && code == 0 && strstr(output, "TEST aged_import PASS") &&
       (strstr(output, "TEST aged_pressure PASS") || strstr(output, "TEST aged_pressure SKIP"))) {
      ++g_pass;
      if (strstr(output, "TEST aged_pressure PASS")) { ++g_pass; }
      hr = S_OK;
   } else {
      step = timed_out ? "child_timeout" : "child_exit";
      hr = timed_out ? HRESULT_FROM_WIN32(WAIT_TIMEOUT) : E_FAIL;
      printf("aged child exit=0x%08lx timed_out=%d\n", (unsigned long)code, timed_out);
   }
done:
   if (FAILED(hr)) {
      ++g_fail;
      if (ad3) {
         DXGI_QUERY_VIDEO_MEMORY_INFO latest = {0};
         if (SUCCEEDED(ad3->lpVtbl->QueryVideoMemoryInfo(ad3, 0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &latest))) {
            mem = latest;
         }
      }
      aged_failure(step, hr, 0, 0, AGED_DIM, DXGI_FORMAT_B8G8R8A8_UNORM, &mem);
   }
   free(output); free(pixels);
   if (shared) { CloseHandle(shared); }
   AGED_RELEASE(resource); AGED_RELEASE(tex); AGED_RELEASE(ad3);
}
#undef AGED_RELEASE

/* ---- -sharex：扩展资源共享的组合判据 ---------------------------------------------------------------- */

/* 扩展格式表：扩展格式里非 YUV 的每一种（视频编解码一组暂缓，不在表里）。
 * 建共享纹理用 fmt；拷贝源与 staging 用 typed（TYPELESS 给同族有类型，其余与 fmt 相同）；layout / enc
 * 决定期望位怎么装；cmpb 是逐像素参与比对的字节数（B8G8R8X8 的 X 通道内容不比）。 */
enum { SX_L_RGBA8, SX_L_BGRA8, SX_L_BGRX8, SX_L_RGBA16, SX_L_RGBA32, SX_L_R8, SX_L_R16, SX_L_R32, SX_L_R10G10B10A2 };
enum { SX_E_INT, SX_E_F16, SX_E_F32 }; /* 通道位的装法：整数直装字节 / 16 位 half / 32 位 float（其余位补齐） */

typedef struct {
   const char *name;
   DXGI_FORMAT fmt;
   DXGI_FORMAT typed;
   unsigned char layout;
   unsigned char enc;
   unsigned char bpp;
   unsigned char cmpb;
} sx_fmt;

static const sx_fmt sx_fmts[] = {
   {"r32g32b32a32_typeless", DXGI_FORMAT_R32G32B32A32_TYPELESS, DXGI_FORMAT_R32G32B32A32_FLOAT, SX_L_RGBA32, SX_E_F32, 16, 16},
   {"r32g32b32a32_uint", DXGI_FORMAT_R32G32B32A32_UINT, DXGI_FORMAT_R32G32B32A32_UINT, SX_L_RGBA32, SX_E_INT, 16, 16},
   {"r32g32b32a32_sint", DXGI_FORMAT_R32G32B32A32_SINT, DXGI_FORMAT_R32G32B32A32_SINT, SX_L_RGBA32, SX_E_INT, 16, 16},
   {"r32g32b32a32_float", DXGI_FORMAT_R32G32B32A32_FLOAT, DXGI_FORMAT_R32G32B32A32_FLOAT, SX_L_RGBA32, SX_E_F32, 16, 16},
   {"r16g16b16a16_typeless", DXGI_FORMAT_R16G16B16A16_TYPELESS, DXGI_FORMAT_R16G16B16A16_FLOAT, SX_L_RGBA16, SX_E_F16, 8, 8},
   {"r16g16b16a16_unorm", DXGI_FORMAT_R16G16B16A16_UNORM, DXGI_FORMAT_R16G16B16A16_UNORM, SX_L_RGBA16, SX_E_INT, 8, 8},
   {"r16g16b16a16_uint", DXGI_FORMAT_R16G16B16A16_UINT, DXGI_FORMAT_R16G16B16A16_UINT, SX_L_RGBA16, SX_E_INT, 8, 8},
   {"r16g16b16a16_snorm", DXGI_FORMAT_R16G16B16A16_SNORM, DXGI_FORMAT_R16G16B16A16_SNORM, SX_L_RGBA16, SX_E_INT, 8, 8},
   {"r16g16b16a16_sint", DXGI_FORMAT_R16G16B16A16_SINT, DXGI_FORMAT_R16G16B16A16_SINT, SX_L_RGBA16, SX_E_INT, 8, 8},
   {"r16g16b16a16_float", DXGI_FORMAT_R16G16B16A16_FLOAT, DXGI_FORMAT_R16G16B16A16_FLOAT, SX_L_RGBA16, SX_E_F16, 8, 8},
   {"r10g10b10a2_uint", DXGI_FORMAT_R10G10B10A2_UINT, DXGI_FORMAT_R10G10B10A2_UINT, SX_L_R10G10B10A2, SX_E_INT, 4, 4},
   {"r8g8b8a8_typeless", DXGI_FORMAT_R8G8B8A8_TYPELESS, DXGI_FORMAT_R8G8B8A8_UNORM, SX_L_RGBA8, SX_E_INT, 4, 4},
   {"r8g8b8a8_unorm", DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM, SX_L_RGBA8, SX_E_INT, 4, 4},
   {"r8g8b8a8_unorm_srgb", DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, SX_L_RGBA8, SX_E_INT, 4, 4},
   {"r8g8b8a8_uint", DXGI_FORMAT_R8G8B8A8_UINT, DXGI_FORMAT_R8G8B8A8_UINT, SX_L_RGBA8, SX_E_INT, 4, 4},
   {"r8g8b8a8_snorm", DXGI_FORMAT_R8G8B8A8_SNORM, DXGI_FORMAT_R8G8B8A8_SNORM, SX_L_RGBA8, SX_E_INT, 4, 4},
   {"r8g8b8a8_sint", DXGI_FORMAT_R8G8B8A8_SINT, DXGI_FORMAT_R8G8B8A8_SINT, SX_L_RGBA8, SX_E_INT, 4, 4},
   {"b8g8r8a8_typeless", DXGI_FORMAT_B8G8R8A8_TYPELESS, DXGI_FORMAT_B8G8R8A8_UNORM, SX_L_BGRA8, SX_E_INT, 4, 4},
   {"b8g8r8x8_typeless", DXGI_FORMAT_B8G8R8X8_TYPELESS, DXGI_FORMAT_B8G8R8X8_UNORM, SX_L_BGRX8, SX_E_INT, 4, 3},
   {"r32_typeless", DXGI_FORMAT_R32_TYPELESS, DXGI_FORMAT_R32_FLOAT, SX_L_R32, SX_E_F32, 4, 4},
   {"r32_float", DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_FLOAT, SX_L_R32, SX_E_F32, 4, 4},
   {"r32_uint", DXGI_FORMAT_R32_UINT, DXGI_FORMAT_R32_UINT, SX_L_R32, SX_E_INT, 4, 4},
   {"r32_sint", DXGI_FORMAT_R32_SINT, DXGI_FORMAT_R32_SINT, SX_L_R32, SX_E_INT, 4, 4},
   {"r16_typeless", DXGI_FORMAT_R16_TYPELESS, DXGI_FORMAT_R16_FLOAT, SX_L_R16, SX_E_F16, 2, 2},
   {"r16_float", DXGI_FORMAT_R16_FLOAT, DXGI_FORMAT_R16_FLOAT, SX_L_R16, SX_E_F16, 2, 2},
   {"r16_unorm", DXGI_FORMAT_R16_UNORM, DXGI_FORMAT_R16_UNORM, SX_L_R16, SX_E_INT, 2, 2},
   {"r16_uint", DXGI_FORMAT_R16_UINT, DXGI_FORMAT_R16_UINT, SX_L_R16, SX_E_INT, 2, 2},
   {"r16_snorm", DXGI_FORMAT_R16_SNORM, DXGI_FORMAT_R16_SNORM, SX_L_R16, SX_E_INT, 2, 2},
   {"r16_sint", DXGI_FORMAT_R16_SINT, DXGI_FORMAT_R16_SINT, SX_L_R16, SX_E_INT, 2, 2},
   {"r8_typeless", DXGI_FORMAT_R8_TYPELESS, DXGI_FORMAT_R8_UNORM, SX_L_R8, SX_E_INT, 1, 1},
   {"r8_unorm", DXGI_FORMAT_R8_UNORM, DXGI_FORMAT_R8_UNORM, SX_L_R8, SX_E_INT, 1, 1},
   {"r8_uint", DXGI_FORMAT_R8_UINT, DXGI_FORMAT_R8_UINT, SX_L_R8, SX_E_INT, 1, 1},
   {"r8_snorm", DXGI_FORMAT_R8_SNORM, DXGI_FORMAT_R8_SNORM, SX_L_R8, SX_E_INT, 1, 1},
   {"r8_sint", DXGI_FORMAT_R8_SINT, DXGI_FORMAT_R8_SINT, SX_L_R8, SX_E_INT, 1, 1},
   {"a8_unorm", DXGI_FORMAT_A8_UNORM, DXGI_FORMAT_A8_UNORM, SX_L_R8, SX_E_INT, 1, 1},
};

static const sx_fmt sx_r8g8b8a8 = {"r8g8b8a8_unorm", DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
                                   SX_L_RGBA8, SX_E_INT, 4, 4};

/* float 的 32 位表示（装期望位用） */
static unsigned
sx_f32b(float x)
{
   unsigned u;
   memcpy(&u, &x, 4);
   return u;
}

/* float 的 16 位表示（IEEE 754 binary16，尾数截断：装进期望位的值与读回逐位相同即可） */
static unsigned short
sx_f16h(float x)
{
   unsigned u;
   memcpy(&u, &x, 4);
   const unsigned sign = (u >> 16) & 0x8000u;
   const int e10 = (int)((u >> 23) & 0xFFu) - 127 + 15;
   const unsigned m = u & 0x7FFFFFu;
   if (e10 >= 31) {
      return (unsigned short)(sign | 0x7C00u); /* 本探针的图样到不了这里，保险 */
   }
   if (e10 <= 0) {
      return (unsigned short)sign; /* 与前一项相同：图样都是常规数 */
   }
   return (unsigned short)(sign | ((unsigned)e10 << 10) | (m >> 13));
}

/* 子资源号的图样字节：固定算式，创建方与打开方各自算出同一份（0x37 与 256 互质，单字节已互异） */
static void
sx_pattern(unsigned sub, unsigned char pb[4])
{
   pb[0] = (unsigned char)(0x1F + sub * 0x37);
   pb[1] = (unsigned char)(0xA6 - sub * 0x5D);
   pb[2] = (unsigned char)(0x4B + sub * 0xB1);
   pb[3] = (unsigned char)(0xE2 + sub * 0x23);
}

/* 期望图样的原始位：按格式布局把图样字节装进 bpp 字节。写与读都按位进行（临时纹理 init data →
 * CopySubresourceRegion → CopyResource → staging Map），格式语义不影响内容，比对可以逐字节比 */
static void
sx_texel(const sx_fmt *f, const unsigned char pb[4], unsigned char *out)
{
   switch (f->layout) {
   case SX_L_RGBA8:
      out[0] = pb[0];
      out[1] = pb[1];
      out[2] = pb[2];
      out[3] = pb[3];
      break;
   case SX_L_BGRA8: /* 内存序 B,G,R,A */
   case SX_L_BGRX8: /* X 通道不进判据，装 0（cmpb = 3 只比前三字节） */
      out[0] = pb[2];
      out[1] = pb[1];
      out[2] = pb[0];
      out[3] = 0;
      break;
   case SX_L_RGBA16:
   case SX_L_RGBA32:
   case SX_L_R8:
   case SX_L_R16:
   case SX_L_R32:
   case SX_L_R10G10B10A2: {
      /* 通道值：整数族按字节铺开（16 位取低半 ×257、32 位 ×0x01010101），float 族换成位；
       * R10G10B10A2 的通道位宽仅有 10 / 2 位，直接用字节原值 */
      unsigned cv[4];
      for (int i = 0; i < 4; i++) {
         if (f->enc == SX_E_F32) {
            cv[i] = sx_f32b(pb[i] / 255.0f);
         } else if (f->enc == SX_E_F16) {
            cv[i] = sx_f16h(pb[i] / 255.0f);
         } else if (f->layout == SX_L_R10G10B10A2) {
            cv[i] = pb[i];
         } else {
            cv[i] = f->bpp >= 2 ? pb[i] * 0x01010101u : (unsigned)pb[i];
         }
      }
      if (f->layout == SX_L_R8) {
         out[0] = (unsigned char)cv[0];
      } else if (f->layout == SX_L_RGBA16 || f->layout == SX_L_R16) {
         const unsigned n = f->layout == SX_L_R16 ? 1 : 4;
         for (unsigned i = 0; i < n; i++) {
            const unsigned short v = (unsigned short)(cv[i] & 0xFFFFu);
            out[2 * i] = (unsigned char)(v & 0xFFu);
            out[2 * i + 1] = (unsigned char)(v >> 8);
         }
      } else if (f->layout == SX_L_RGBA32 || f->layout == SX_L_R32) {
         const unsigned n = f->layout == SX_L_R32 ? 1 : 4;
         for (unsigned i = 0; i < n; i++) {
            for (unsigned b = 0; b < 4; b++) {
               out[4 * i + b] = (unsigned char)((cv[i] >> (8 * b)) & 0xFFu);
            }
         }
      } else { /* R10G10B10A2：R/G/B 各 10 位、A 2 位 */
         const unsigned v = (cv[0] & 0x3FFu) | ((cv[1] & 0x3FFu) << 10) | ((cv[2] & 0x3FFu) << 20) |
                            ((cv[3] & 3u) << 30);
         for (unsigned b = 0; b < 4; b++) {
            out[b] = (unsigned char)((v >> (8 * b)) & 0xFFu);
         }
      }
      break;
   }
   default:
      break;
   }
}

/* 按 DXGI 格式查表；打开方收不到表里的格式时回 NULL（失败行带 fmt= 原值） */
static const sx_fmt *
sx_find_fmt(unsigned fmt)
{
   for (unsigned i = 0; i < sizeof(sx_fmts) / sizeof(sx_fmts[0]); i++) {
      if ((unsigned)sx_fmts[i].fmt == fmt) {
         return &sx_fmts[i];
      }
   }
   return NULL;
}

/* FNV-1a：一行内 w*bpp 字节、行距按 pitch 跳过（genmips 的 mips >= 1 级没有可预写的图样，
 * 创建方与打开方各算一遍逐字节内容哈希来对齐） */
static unsigned long long
sx_hash_rows(const void *rows, unsigned pitch, unsigned w, unsigned h, unsigned bpp)
{
   const unsigned char *p = (const unsigned char *)rows;
   unsigned long long v = 0xcbf29ce484222325ull;
   for (unsigned y = 0; y < h; y++) {
      for (unsigned i = 0; i < (size_t)w * bpp; i++) {
         v = (v ^ p[(size_t)y * pitch + i]) * 0x100000001b3ull;
      }
   }
   return v;
}

/* 整张资源拷进 staging（TYPELESS 用同族有类型格式）；失败回 NULL，*hr 带原因 */
static ID3D11Texture2D *
sx_stage_make(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const sx_fmt *f,
              const D3D11_TEXTURE2D_DESC *td, HRESULT *hr)
{
   D3D11_TEXTURE2D_DESC sd = *td;
   ID3D11Texture2D *stg = NULL;
   sd.Format = f->typed;
   sd.Usage = D3D11_USAGE_STAGING;
   sd.BindFlags = 0;
   sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   sd.MiscFlags = 0;
   *hr = dev->lpVtbl->CreateTexture2D(dev, &sd, NULL, &stg);
   if (FAILED(*hr) || stg == NULL) {
      return NULL;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
   return stg;
}

/* 把每个子资源的图样经"同格式临时纹理 + CopySubresourceRegion"写进共享资源（按位拷贝，不走 Clear /
 * 着色器，格式语义不影响内容）；失败回 0，*step / *phr 带原因 */
static int
sx_write_all(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const sx_fmt *f,
             const D3D11_TEXTURE2D_DESC *td, const char **step, HRESULT *phr)
{
   unsigned sub = 0;
   for (unsigned a = 0; a < td->ArraySize; a++) {
      for (unsigned m = 0; m < td->MipLevels; m++, sub++) {
         const unsigned w = td->Width >> m;
         const unsigned h = td->Height >> m;
         const size_t rowb = (size_t)w * f->bpp;
         unsigned char pb[4];
         unsigned char texel[16];
         unsigned char *rows;
         D3D11_TEXTURE2D_DESC sd;
         D3D11_SUBRESOURCE_DATA id;
         ID3D11Texture2D *src = NULL;
         sx_pattern(sub, pb);
         sx_texel(f, pb, texel);
         /* init data 要覆盖全部 h 行（每行 SysMemPitch 字节）：只给一行时其余行读到堆上的别的东西 */
         rows = (unsigned char *)malloc(rowb * h);
         if (rows == NULL) {
            *step = "oom";
            *phr = E_OUTOFMEMORY;
            return 0;
         }
         for (unsigned x = 0; x < w; x++) {
            memcpy(rows + (size_t)x * f->bpp, texel, f->bpp);
         }
         for (unsigned y = 1; y < h; y++) {
            memcpy(rows + (size_t)y * rowb, rows, rowb);
         }
         sd = *td;
         sd.Width = w;
         sd.Height = h;
         sd.MipLevels = 1;
         sd.ArraySize = 1;
         sd.Format = f->typed;
         sd.SampleDesc.Count = 1;
         sd.SampleDesc.Quality = 0;
         sd.Usage = D3D11_USAGE_DEFAULT;
         sd.BindFlags = 0;
         sd.CPUAccessFlags = 0;
         sd.MiscFlags = 0;
         id.pSysMem = rows;
         id.SysMemPitch = (UINT)rowb;
         id.SysMemSlicePitch = 0;
         *phr = dev->lpVtbl->CreateTexture2D(dev, &sd, &id, &src);
         free(rows);
         if (FAILED(*phr) || src == NULL) {
            *step = "create_pattern_src";
            return 0;
         }
         ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)tex, sub, 0, 0, 0, (ID3D11Resource *)src, 0,
                                            NULL);
         src->lpVtbl->Release(src);
      }
   }
   return 1;
}

/* 逐子资源比对 staging 里的内容：hash 为空时每一级都比期望图样；hash 非空（genmips）时 sub 0 比图样、
 * mips >= 1 级比创建方算的哈希。全对回 0；不符回 1，*fail_step 与 *msg 带子资源号、HRESULT 或首个
 * 坏像素的两侧原值 */
static int
sx_stage_cmp(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const sx_fmt *f,
             const D3D11_TEXTURE2D_DESC *td, const unsigned long long *hash,
             const char **fail_step, char *msg, size_t msgsz)
{
   HRESULT hr = 0;
   *fail_step = NULL;
   msg[0] = 0;
   ID3D11Texture2D *stg = sx_stage_make(dev, ctx, tex, f, td, &hr);
   if (stg == NULL) {
      *fail_step = "stage";
      snprintf(msg, msgsz, "hr=0x%08lx", (unsigned long)hr);
      return 1;
   }
   for (unsigned sub = 0; sub < td->ArraySize * td->MipLevels; sub++) {
      const unsigned m = sub % td->MipLevels;
      const unsigned w = td->Width >> m;
      const unsigned h = td->Height >> m;
      D3D11_MAPPED_SUBRESOURCE mp;
      memset(&mp, 0, sizeof(mp));
      hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, sub, D3D11_MAP_READ, 0, &mp);
      if (FAILED(hr) || mp.pData == NULL) {
         *fail_step = "map";
         snprintf(msg, msgsz, "sub=%u hr=0x%08lx", sub, (unsigned long)hr);
         stg->lpVtbl->Release(stg);
         return 1;
      }
      if (hash != NULL && sub >= 1) {
         const unsigned long long got = sx_hash_rows(mp.pData, mp.RowPitch, w, h, f->bpp);
         if (got != hash[sub - 1]) {
            *fail_step = "compare";
            snprintf(msg, msgsz, "sub=%u hash got=%016llx want=%016llx", sub, (unsigned long long)got,
                     (unsigned long long)hash[sub - 1]);
            ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, sub);
            stg->lpVtbl->Release(stg);
            return 1;
         }
      } else {
         unsigned char pb[4];
         unsigned char want[16];
         sx_pattern(sub, pb);
         sx_texel(f, pb, want);
         for (unsigned y = 0; y < h && *fail_step == NULL; y++) {
            const unsigned char *row = (const unsigned char *)mp.pData + (size_t)y * mp.RowPitch;
            for (unsigned x = 0; x < w; x++) {
               if (memcmp(row + (size_t)x * f->bpp, want, f->cmpb) != 0) {
                  char gs[40], ws[40];
                  for (unsigned b = 0; b < f->cmpb; b++) {
                     snprintf(gs + 2 * b, sizeof(gs) - 2 * b, "%02x", row[(size_t)x * f->bpp + b]);
                     snprintf(ws + 2 * b, sizeof(ws) - 2 * b, "%02x", want[b]);
                  }
                  *fail_step = "compare";
                  snprintf(msg, msgsz, "sub=%u px(%u,%u) got=%s want=%s", sub, x, y, gs, ws);
                  break;
               }
            }
         }
         if (*fail_step != NULL) {
            ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, sub);
            stg->lpVtbl->Release(stg);
            return 1;
         }
      }
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, sub);
   }
   stg->lpVtbl->Release(stg);
   return 0;
}

/* 逐子资源算内容哈希（genmips 用，mips >= 1 级；要求 ArraySize == 1，sub 即级号）；失败回 1 */
static int
sx_stage_hash(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const D3D11_TEXTURE2D_DESC *td,
              unsigned bpp, unsigned long long *hash, unsigned nhash, const char **fail_step, char *msg,
              size_t msgsz)
{
   const sx_fmt *f = &sx_r8g8b8a8;
   HRESULT hr = 0;
   ID3D11Texture2D *stg = sx_stage_make(dev, ctx, tex, f, td, &hr);
   if (stg == NULL) {
      *fail_step = "stage";
      snprintf(msg, msgsz, "hr=0x%08lx", (unsigned long)hr);
      return 1;
   }
   for (unsigned m = 1; m <= nhash; m++) {
      const unsigned w = td->Width >> m;
      const unsigned h = td->Height >> m;
      D3D11_MAPPED_SUBRESOURCE mp;
      memset(&mp, 0, sizeof(mp));
      hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, m, D3D11_MAP_READ, 0, &mp);
      if (FAILED(hr) || mp.pData == NULL) {
         *fail_step = "map";
         snprintf(msg, msgsz, "sub=%u hr=0x%08lx", m, (unsigned long)hr);
         stg->lpVtbl->Release(stg);
         return 1;
      }
      hash[m - 1] = sx_hash_rows(mp.pData, mp.RowPitch, w, h, bpp);
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, m);
   }
   stg->lpVtbl->Release(stg);
   return 0;
}

/* sharex 各项的判据行：PASS 只报名字；FAIL 带哪一步、子资源号与 HRESULT 或首个坏像素 */
static void
sx_count(int ok, const char *name, const char *detail)
{
   if (ok) {
      ++g_pass;
      printf("TEST %-16s PASS\n", name);
   } else {
      ++g_fail;
      printf("TEST %-16s FAIL %s\n", name, detail);
   }
}

/* ExtendedResourceSharing = 0：运行时不放行扩展组合，扩展项记 SKIP（不计对错） */
static void
sx_skip(const char *name)
{
   printf("TEST %-16s SKIP\n", name);
}

/* 设备功能等级不够等原因的 SKIP：记下原因（程序输出用英文） */
static void
sx_skip_reason(const char *name, const char *reason)
{
   printf("TEST %-16s SKIP %s\n", name, reason);
}

typedef struct {
   const char *name; /* TEST 行的名字 */
   const sx_fmt *f;  /* NULL = R8G8B8A8_UNORM */
   unsigned mips;
   unsigned layers;
   unsigned bind;   /* BindFlags；扩展共享允许无绑定 */
   unsigned misc;   /* SHARED 之外的 MiscFlags 位 */
   int nt;          /* 1 = NT 句柄（MISC_SHARED_NTHANDLE + CreateSharedHandle / OpenSharedResource1） */
   int genmips;     /* 1 = 创建方 GenerateMips，mips >= 1 级按哈希比对 */
} sx_item;

/* 一项扩展共享判据：建 → 写图样 → 等 GPU → 父侧自校验（genmips：先验证写图样，再 GenerateMips 后取
 * 哈希）→ 取句柄 → 子进程打开、读回、比对。FAIL 行带 step（create / write / wait / verify / hash /
 * handle / 子进程的 step）与 hr 或首个坏像素。 */
static void
sx_run_item(ID3D11Device *dev, ID3D11DeviceContext *ctx, const LUID *luid, const sx_item *it)
{
   const sx_fmt *f = it->f ? it->f : &sx_r8g8b8a8;
   char detail[160];
   const char *step = "create";
   HRESULT hr = 0;
   ID3D11Texture2D *tex = NULL;
   HANDLE sh = NULL;
   unsigned long long hash[6];
   unsigned nhash = 0;
   int ok = 0;

   detail[0] = 0;
   {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = RT_SIZE;
      td.Height = RT_SIZE;
      td.MipLevels = it->mips;
      td.ArraySize = it->layers;
      td.Format = f->fmt;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = it->bind;
      td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | (unsigned)it->misc |
                     (it->nt ? D3D11_RESOURCE_MISC_SHARED_NTHANDLE : 0u);
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &tex);
      if (FAILED(hr) || tex == NULL) {
         snprintf(detail, sizeof(detail), "step=create hr=0x%08lx", (unsigned long)hr);
         goto out;
      }

      step = "write";
      if (!sx_write_all(dev, ctx, tex, f, &td, &step, &hr)) {
         snprintf(detail, sizeof(detail), "step=%s hr=0x%08lx", step, (unsigned long)hr);
         goto out;
      }

      step = "wait";
      {
         const char *how = "?";
         if (!wait_gpu_done(dev, ctx, tex, &how)) {
            snprintf(detail, sizeof(detail), "step=wait hr=0x00000000");
            goto out;
         }
      }

      step = "verify";
      {
         const char *fs = NULL;
         char msg[128];
         if (sx_stage_cmp(dev, ctx, tex, f, &td, NULL, &fs, msg, sizeof(msg))) {
            snprintf(detail, sizeof(detail), "step=verify %s %s", fs, msg);
            goto out;
         }
      }

      if (it->genmips) {
         /* GenerateMips 重算 mips >= 1 级（过滤结果没有可预写的图样）：父侧算各级哈希，子进程按哈希对齐 */
         D3D11_SHADER_RESOURCE_VIEW_DESC sd;
         ID3D11ShaderResourceView *srv = NULL;
         memset(&sd, 0, sizeof(sd));
         sd.Format = f->typed;
         sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
         sd.Texture2D.MostDetailedMip = 0;
         sd.Texture2D.MipLevels = it->mips;
         step = "srv";
         hr = dev->lpVtbl->CreateShaderResourceView(dev, (ID3D11Resource *)tex, &sd, &srv);
         if (FAILED(hr) || srv == NULL) {
            snprintf(detail, sizeof(detail), "step=srv hr=0x%08lx", (unsigned long)hr);
            goto out;
         }
         ctx->lpVtbl->GenerateMips(ctx, srv);
         srv->lpVtbl->Release(srv);
         step = "wait";
         {
            const char *how = "?";
            if (!wait_gpu_done(dev, ctx, tex, &how)) {
               snprintf(detail, sizeof(detail), "step=wait hr=0x00000000");
               goto out;
            }
         }
         step = "hash";
         {
            const char *fs = NULL;
            char msg[128];
            nhash = it->mips - 1;
            if (sx_stage_hash(dev, ctx, tex, &td, f->bpp, hash, nhash, &fs, msg, sizeof(msg))) {
               nhash = 0;
               snprintf(detail, sizeof(detail), "step=hash %s %s", fs, msg);
               goto out;
            }
         }
         printf("    hashes m1..m%u =", nhash);
         for (unsigned i = 0; i < nhash; i++) {
            printf(" %016llx", (unsigned long long)hash[i]);
         }
         printf("\n");
      }

      step = "handle";
      if (it->nt) {
         IDXGIResource1 *r1 = NULL;
         hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&r1);
         if (SUCCEEDED(hr) && r1 != NULL) {
            SECURITY_ATTRIBUTES sa; /* 可继承：子进程靠 CreateProcess(bInheritHandles=TRUE) 保值（同 -share） */
            memset(&sa, 0, sizeof(sa));
            sa.nLength = sizeof(sa);
            sa.bInheritHandle = TRUE;
            hr = r1->lpVtbl->CreateSharedHandle(r1, &sa, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                                NULL, &sh);
            r1->lpVtbl->Release(r1);
         }
      } else {
         IDXGIResource *r0 = NULL;
         hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&r0);
         if (SUCCEEDED(hr) && r0 != NULL) {
            hr = r0->lpVtbl->GetSharedHandle(r0, &sh);
            r0->lpVtbl->Release(r0);
         }
      }
      if (FAILED(hr) || sh == NULL) {
         snprintf(detail, sizeof(detail), "step=handle hr=0x%08lx", (unsigned long)hr);
         goto out;
      }

      step = "child";
      {
         char args[560];
         char cout[4096];
         int timed_out = 0;
         DWORD gle = 0, code = 0;
         int n = snprintf(args, sizeof(args), "-sharexchild %s %s 0x%llx 0x%x:0x%x", it->name,
                          it->nt ? "nt" : "legacy", (unsigned long long)(uintptr_t)sh,
                          (unsigned)(DWORD)luid->HighPart, (unsigned)(DWORD)luid->LowPart);
         for (unsigned i = 0; i < nhash && n > 0 && n < (int)sizeof(args); i++) {
            n += snprintf(args + n, sizeof(args) - (size_t)n, " %016llx", (unsigned long long)hash[i]);
         }
         const int rc = spawn_child(args, it->nt ? sh : NULL, cout, sizeof(cout), &code, &timed_out, &gle, 0);
         const char *key = reprint_child(cout, "SHAREXCHILD ");
         if (rc < 0) {
            snprintf(detail, sizeof(detail), "step=spawn hr=0x%08lx",
                     (unsigned long)HRESULT_FROM_WIN32(gle));
         } else if (timed_out) {
            snprintf(detail, sizeof(detail), "step=child_timeout hr=0x00000000");
         } else if (code == 0 && key != NULL) {
            ok = 1;
         } else if (key != NULL) {
            /* 子进程的 FAIL 关键行：step= 起整段原样写入 TEST 行（step / sub / hr / px 都在） */
            const char *st = strstr(key, "step=");
            if (st != NULL) {
               snprintf(detail, sizeof(detail), "%.*s", (int)strcspn(st, "\r\n"), st);
            } else {
               snprintf(detail, sizeof(detail), "step=child_fail hr=0x%08lx", (unsigned long)code);
            }
         } else {
            snprintf(detail, sizeof(detail), "step=child_exit hr=0x%08lx", (unsigned long)code);
         }
      }
   }
out:
   sx_count(ok, it->name, detail);
   if (it->nt && sh != NULL) {
      CloseHandle(sh); /* NT 句柄归调用方关；旧式全局句柄不是真句柄（同 -share） */
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
}

/* sharex_buffer：带 SHARED 的缓冲。D3D11.1 的共享页只写二维纹理，运行时收不收缓冲没有承诺；这里把
 * 运行时与驱动的答复原样记下（建成没有、取句柄成没成、子进程打开成没成），记 INFO 不判对错。 */
static void
sx_run_buffer(ID3D11Device *dev, ID3D11DeviceContext *ctx, const LUID *luid)
{
   D3D11_BUFFER_DESC bd;
   HRESULT hr, hh = (HRESULT)0x80004005L, ho = (HRESULT)0x80004005L; /* E_FAIL = 没走到那一步 */
   ID3D11Buffer *buf = NULL;
   HANDLE sh = NULL;
   int spawned = 0;   /* 1 = 子进程起来了（spawn_child 返回 0） */
   int spawn_rc = -1;
   int timed_out = 0;
   DWORD gle = 0, code = 0;

   (void)ctx;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = 256;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
   hr = dev->lpVtbl->CreateBuffer(dev, &bd, NULL, &buf);
   if (SUCCEEDED(hr) && buf != NULL) {
      IDXGIResource *r = NULL;
      hh = buf->lpVtbl->QueryInterface(buf, &IID_IDXGIResource, (void **)&r);
      if (SUCCEEDED(hh) && r != NULL) {
         hh = r->lpVtbl->GetSharedHandle(r, &sh);
         r->lpVtbl->Release(r);
      }
      if (SUCCEEDED(hh) && sh != NULL) {
         char args[200];
         char cout[2048];
         snprintf(args, sizeof(args), "-sharexchild sharex_buffer legacy 0x%llx 0x%x:0x%x",
                  (unsigned long long)(uintptr_t)sh, (unsigned)(DWORD)luid->HighPart,
                  (unsigned)(DWORD)luid->LowPart);
         const int rc = spawn_child(args, NULL, cout, sizeof(cout), &code, &timed_out, &gle, 0);
         spawn_rc = rc;
         spawned = (rc == 0);
         const char *key = reprint_child(cout, "SHAREXCHILD ");
         if (rc == 0 && !timed_out && key != NULL) {
            char keyline[256], hrs[24];
            size_t kl = 0;
            while (key[kl] && key[kl] != '\n' && kl < sizeof(keyline) - 1) {
               keyline[kl] = key[kl];
               kl++;
            }
            keyline[kl] = 0;
            share_kv(keyline, "hr", hrs, sizeof(hrs), "8007ffff");
            ho = (HRESULT)strtoul(hrs, NULL, 16);
         } else {
            ho = (HRESULT)0x80004005L; /* 子进程没运行成：按没走到算 */
         }
      }
      buf->lpVtbl->Release(buf);
   }
   printf("TEST sharex_buffer INFO create=0x%08lx handle=0x%08lx open=0x%08lx\n", (unsigned long)hr,
          (unsigned long)hh, (unsigned long)ho);
   /* 子进程没有启动（或没给出关键行）时，把对象、字段与取值写清：
    * 对象 = 带 MISC_SHARED 的缓冲；字段 = CreateBuffer 的答复 / GetSharedHandle 的
    * 答复 / 共享句柄的值 / 子进程启动的返回值与 GetLastError / 子进程的退出码。
    * 该项前后没有 "child pid=" 行（spawn_child 成功时必打那一行）时，跨进程打开那一步
    * 没有发生，open=0x80004005 是本函数里的占位值。 */
   if (!spawned || ho == (HRESULT)0x80004005L) {
      printf("    sharex_buffer: cross-process open not reached: CreateBuffer hr=0x%08lx "
             "GetSharedHandle hr=0x%08lx shared handle=0x%llx spawn rc=%d gle=0x%08lx "
             "child exit=0x%lx timed_out=%d\n",
             (unsigned long)hr, (unsigned long)hh, (unsigned long long)(uintptr_t)sh,
             spawn_rc, (unsigned long)gle, (unsigned long)code, timed_out);
   }
}

/* sharex_reject_<项>：五种不可共享组合。期望"建资源失败"；WARP 实测（ERS = 1）
 * 五种里仅有 RESOURCE_CLAMP 在 CreateTexture2D 就回 E_INVALIDARG，其余四种建成、取旧式句柄都不回错——
 * 所以判据按整条链走：建成不回错就再取句柄，句柄也不回错就让子进程打开，三步全不回错才判 FAIL。
 * 三个 HRESULT 都记下。 */
static void
sx_run_rejects(ID3D11Device *dev, const LUID *luidx)
{
   static const struct {
      const char *name;
      DXGI_FORMAT fmt;
      unsigned bind;
      unsigned misc;
      unsigned usage;
      unsigned samples;
      unsigned layers;
      unsigned cpu;
   } rj[] = {
      {"sharex_reject_ds", DXGI_FORMAT_D32_FLOAT, D3D11_BIND_DEPTH_STENCIL, 0u, D3D11_USAGE_DEFAULT, 1, 1, 0u},
      {"sharex_reject_msaa", DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
       0u, D3D11_USAGE_DEFAULT, 4, 1, 0u},
      {"sharex_reject_clamp", DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
       D3D11_RESOURCE_MISC_RESOURCE_CLAMP, D3D11_USAGE_DEFAULT, 1, 1, 0u},
      {"sharex_reject_usage", DXGI_FORMAT_R8G8B8A8_UNORM, 0u, 0u, D3D11_USAGE_STAGING, 1, 1,
       D3D11_CPU_ACCESS_READ},
      {"sharex_reject_cube", DXGI_FORMAT_R8G8B8A8_UNORM, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
       D3D11_RESOURCE_MISC_TEXTURECUBE, D3D11_USAGE_DEFAULT, 1, 6, 0u},
   };
   for (unsigned i = 0; i < sizeof(rj) / sizeof(rj[0]); i++) {
      D3D11_TEXTURE2D_DESC td;
      ID3D11Texture2D *tex = NULL;
      memset(&td, 0, sizeof(td));
      td.Width = RT_SIZE;
      td.Height = RT_SIZE;
      td.MipLevels = 1;
      td.ArraySize = rj[i].layers;
      td.Format = rj[i].fmt;
      td.SampleDesc.Count = rj[i].samples;
      td.Usage = (D3D11_USAGE)rj[i].usage;
      td.BindFlags = rj[i].bind;
      td.CPUAccessFlags = rj[i].cpu;
      td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | rj[i].misc;
      const HRESULT hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &tex);
      HRESULT hh = (HRESULT)0x80004005L; /* E_FAIL = 前一步就回错了，这一步没走到 */
      HRESULT ho = (HRESULT)0x80004005L;
      char detail[160];
      int rejected;
      if (SUCCEEDED(hr) && tex != NULL) {
         IDXGIResource *r0 = NULL;
         HANDLE sh = NULL;
         HRESULT hq = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&r0);
         if (SUCCEEDED(hq) && r0 != NULL) {
            hh = r0->lpVtbl->GetSharedHandle(r0, &sh);
            r0->lpVtbl->Release(r0);
         } else {
            hh = hq;
         }
         if (SUCCEEDED(hh) && sh != NULL) {
            /* 句柄也拿到了：子进程试着打开（只记打开成没成），把这条链走到哪一步记全 */
            char args[200];
            char cout[2048];
            int timed_out = 0;
            DWORD gle = 0, code = 0;
            snprintf(args, sizeof(args), "-sharexchild %s legacy 0x%llx 0x%x:0x%x", rj[i].name,
                     (unsigned long long)(uintptr_t)sh, (unsigned)(DWORD)luidx->HighPart,
                     (unsigned)(DWORD)luidx->LowPart);
            const int rc = spawn_child(args, NULL, cout, sizeof(cout), &code, &timed_out, &gle, 0);
            const char *key = reprint_child(cout, "SHAREXCHILD ");
            if (rc == 0 && !timed_out && key != NULL) {
               char keyline[256], hrs[24];
               size_t kl = 0;
               while (key[kl] && key[kl] != '\n' && kl < sizeof(keyline) - 1) {
                  keyline[kl] = key[kl];
                  kl++;
               }
               keyline[kl] = 0;
               share_kv(keyline, "hr", hrs, sizeof(hrs), "8007ffff");
               ho = (HRESULT)strtoul(hrs, NULL, 16);
            }
         }
         tex->lpVtbl->Release(tex);
      }
      rejected = FAILED(hr) || tex == NULL || FAILED(hh) || FAILED(ho);
      snprintf(detail, sizeof(detail), "step=create hr=0x%08lx handle=0x%08lx open=0x%08lx%s", (unsigned long)hr,
               (unsigned long)hh, (unsigned long)ho, rejected ? "" : " (shared end to end, no rejection)");
      if (FAILED(hr) || tex == NULL) {
         printf("    rejected with hr=0x%08lx (expected)\n", (unsigned long)hr);
      } else if (FAILED(hh) || FAILED(ho)) {
         printf("    created hr=0x00000000, chain rejected with handle=0x%08lx open=0x%08lx (expected)\n",
                (unsigned long)hh, (unsigned long)ho);
      }
      sx_count(rejected, rj[i].name, detail);
   }
}

/* 设备功能等级低于 11_0 时，先照 sharex_uav 的形状建一次资源，取运行时的
 * 真实答复（D3D11 不许 11_0 以下的二维纹理带 BIND_UNORDERED_ACCESS，运行时在调驱动之前就回
 * E_INVALIDARG），据此决定这一项记 SKIP 还是正常运行。 */
static HRESULT
sx_probe_uav_create(ID3D11Device *dev)
{
   D3D11_TEXTURE2D_DESC td;
   ID3D11Texture2D *tex = NULL;
   HRESULT hr;

   memset(&td, 0, sizeof(td));
   td.Width = RT_SIZE;
   td.Height = RT_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE;
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
   hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &tex);
   if (tex != NULL) {
      tex->lpVtbl->Release(tex);
   }
   return hr;
}

/* -sharex 的编排：开头一行 ExtendedResourceSharing，然后保证组合（旧式与 NT 句柄各一次）→ 扩展组合
 * （ERS = 0 时记 SKIP）→ 扩展格式 → 缓冲（INFO）→ 不可共享组合（期望建资源回错）。不建窗口。
 * dev_fl = 实际建成的设备功能等级（sharex_uav 的 SKIP 判据）。 */
static void
run_sharex(ID3D11Device *dev, ID3D11DeviceContext *ctx, const LUID *luid, D3D_FEATURE_LEVEL dev_fl)
{
   D3D11_FEATURE_DATA_D3D11_OPTIONS opts;
   HRESULT hrf;
   int ers;

   memset(&opts, 0, sizeof(opts));
   hrf = dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_D3D11_OPTIONS, &opts, sizeof(opts));
   ers = SUCCEEDED(hrf) ? (int)opts.ExtendedResourceSharing : 0;
   printf("ExtendedResourceSharing=%d\n", ers);
   if (FAILED(hrf)) {
      printf("    CheckFeatureSupport(D3D11_OPTIONS) hr=0x%08lx, extended items treated as SKIP\n",
             (unsigned long)hrf);
   }

   { /* 保证组合：NT 句柄与旧式句柄各一次 */
      const sx_item base = {"sharex_base", NULL, 1, 1, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
                            0u, 0, 0};
      const sx_item base_nt = {"sharex_base_nt", NULL, 1, 1,
                               D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0u, 1, 0};
      sx_run_item(dev, ctx, luid, &base);
      sx_run_item(dev, ctx, luid, &base_nt);
   }

   if (ers) { /* 扩展组合：多 mip、多层、UAV、GenerateMips、无绑定 */
      static const sx_item ext[] = {
         {"sharex_mips", NULL, 7, 1, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0u, 0, 0},
         {"sharex_array", NULL, 1, 4, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0u, 0, 0},
         {"sharex_mips_array", NULL, 7, 4, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0u, 0, 0},
         {"sharex_uav", NULL, 1, 1, D3D11_BIND_UNORDERED_ACCESS | D3D11_BIND_SHADER_RESOURCE, 0u, 0, 0},
         {"sharex_genmips", NULL, 7, 1, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
          D3D11_RESOURCE_MISC_GENERATE_MIPS, 0, 1},
         {"sharex_nobind", NULL, 1, 1, 0u, 0u, 0, 0},
      };
      for (unsigned i = 0; i < sizeof(ext) / sizeof(ext[0]); i++) {
         /* 设备功能等级低于 11_0 时，D3D11 不许二维纹理带 BIND_UNORDERED_ACCESS：
          * 运行时在调驱动之前就返回 E_INVALIDARG。这一项在低功能等级的设备上记 SKIP
          * 并写明原因（原因里带这次实建的真实答复），驱动不改。 */
         if (strcmp(ext[i].name, "sharex_uav") == 0 &&
             (int)dev_fl < (int)D3D_FEATURE_LEVEL_11_0) {
            const HRESULT hu = sx_probe_uav_create(dev);
            if (FAILED(hu)) {
               char reason[224];
               snprintf(reason, sizeof reason,
                        "device feature level is %s: CreateTexture2D with "
                        "BIND_UNORDERED_ACCESS returns 0x%08lx (D3D11 forbids it below "
                        "feature level 11_0)",
                        fl_name(dev_fl), (unsigned long)hu);
               sx_skip_reason(ext[i].name, reason);
               continue;
            }
            /* 这一档放行了：正常运行这一项 */
         }
         sx_run_item(dev, ctx, luid, &ext[i]);
      }
      /* 扩展格式里非 YUV 的每一种：1 mip、1 层、无绑定（TYPELESS 的拷贝源与 staging 用同族有类型） */
      for (unsigned i = 0; i < sizeof(sx_fmts) / sizeof(sx_fmts[0]); i++) {
         char nbuf[48];
         sx_item it;
         memset(&it, 0, sizeof(it));
         snprintf(nbuf, sizeof(nbuf), "sharex_fmt_%s", sx_fmts[i].name);
         it.name = nbuf;
         it.f = &sx_fmts[i];
         it.mips = 1;
         it.layers = 1;
         sx_run_item(dev, ctx, luid, &it);
      }
   } else {
      printf("    ExtendedResourceSharing=0: extended items (mips/array/fmt/uav/genmips/nobind) SKIP\n");
      sx_skip("sharex_mips");
      sx_skip("sharex_array");
      sx_skip("sharex_mips_array");
      sx_skip("sharex_uav");
      sx_skip("sharex_genmips");
      sx_skip("sharex_nobind");
      for (unsigned i = 0; i < sizeof(sx_fmts) / sizeof(sx_fmts[0]); i++) {
         char nbuf[48];
         snprintf(nbuf, sizeof(nbuf), "sharex_fmt_%s", sx_fmts[i].name);
         sx_skip(nbuf);
      }
   }

   sx_run_buffer(dev, ctx, luid);
   sx_run_rejects(dev, luid);
}

/* -sharex 的子进程公共段：按 LUID 找适配器、自建设备（FL 11_1→10_0，同 -sharechild 的口径）。
 * 建好回 0，失败时 *step 带到哪一步。 */
static int
sx_child_device(const LUID *luid, ID3D11Device **dev_out, ID3D11DeviceContext **ctx_out, const char **flname,
                const char **step)
{
   HRESULT hr;
   IDXGIFactory1 *factory = NULL;
   IDXGIAdapter1 *ad = NULL;

   *dev_out = NULL;
   *ctx_out = NULL;
   *flname = "none";
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr) || factory == NULL) {
      *step = "factory";
      return -1;
   }
   for (int i = 0;; i++) {
      IDXGIAdapter1 *a = NULL;
      DXGI_ADAPTER_DESC1 d;
      if (factory->lpVtbl->EnumAdapters1(factory, i, &a) != S_OK || a == NULL) {
         break;
      }
      memset(&d, 0, sizeof(d));
      a->lpVtbl->GetDesc1(a, &d);
      if (d.AdapterLuid.HighPart == luid->HighPart && d.AdapterLuid.LowPart == luid->LowPart) {
         ad = a;
         break;
      }
      a->lpVtbl->Release(a);
   }
   if (ad == NULL) {
      factory->lpVtbl->Release(factory);
      *step = "adapter";
      return -1;
   }
   {
      const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                        D3D_FEATURE_LEVEL_10_0 };
      D3D_FEATURE_LEVEL got = 0;
      *step = "create_device";
      for (int i = 0; i < 4; i++) {
         hr = D3D11CreateDevice((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fls[i], 1,
                                D3D11_SDK_VERSION, dev_out, &got, ctx_out);
         if (SUCCEEDED(hr) && *dev_out != NULL) {
            *flname = fl_name(got);
            break;
         }
         *dev_out = NULL;
         *ctx_out = NULL;
      }
   }
   ad->lpVtbl->Release(ad);
   factory->lpVtbl->Release(factory);
   return *dev_out != NULL ? 0 : -1;
}

/* -sharexchild（内部参数，由 -sharex 父进程起）：同一 LUID 适配器自建设备 → 打开共享资源（旧式 /
 * NT 继承句柄；sharex_buffer 按 ID3D11Buffer 打开）→ 整张 staging 读回 → 逐子资源比对（genmips 的
 * mips >= 1 级按父进程命令行带来的 FNV-1a 哈希，sub 0 仍比图样）。单行纪律：正常只打一条关键行
 * `SHAREXCHILD <name> PASS|FAIL step=<步> …`（stdout 无缓冲，被 TerminateProcess 也保得住已写的行）。
 * 退出码 0 = PASS、1 = FAIL；父进程把关键行折进自己的 TEST 行。 */
static int
run_sharex_child(const char *name, int nt, unsigned long long handle, const LUID *luid,
                 const unsigned long long *hash, unsigned nhash)
{
   const int isbuf = strcmp(name, "sharex_buffer") == 0;
   const char *step = "open_adapter";
   const char *flname = "none";
   HRESULT hr = 0;
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   ID3D11Device1 *d1 = NULL;
   ID3D11Resource *res = NULL;
   int ok = 0;

   setvbuf(stdout, NULL, _IONBF, 0);
   g_step = "sharex_child";
   if (sx_child_device(luid, &dev, &ctx, &flname, &step) != 0) {
      goto done;
   }
   step = "qi_device1";
   if (nt) {
      hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D11Device1, (void **)&d1);
      if (FAILED(hr) || d1 == NULL) {
         goto done;
      }
   }
   step = nt ? "open_shared_resource1" : "open_shared_resource";
   if (nt) {
      hr = d1->lpVtbl->OpenSharedResource1(d1, (HANDLE)(uintptr_t)handle, &IID_ID3D11Resource, (void **)&res);
   } else {
      hr = dev->lpVtbl->OpenSharedResource(dev, (HANDLE)(uintptr_t)handle, &IID_ID3D11Resource, (void **)&res);
   }
   if (FAILED(hr) || res == NULL) {
      goto done;
   }
   if (isbuf) {
      ok = 1; /* 缓冲只记打开成没成，不比对内容 */
      goto done;
   }
   if (strncmp(name, "sharex_reject_", 14) == 0) {
      ok = 1; /* 不可共享组合的链路探查：只记打开成没成，不比对内容 */
      goto done;
   }
   {
      ID3D11Texture2D *tex = NULL;
      D3D11_TEXTURE2D_DESC td;
      const sx_fmt *f;
      const char *fs = NULL;
      char msg[128];
      step = "qi_texture2d";
      hr = res->lpVtbl->QueryInterface(res, &IID_ID3D11Texture2D, (void **)&tex);
      if (FAILED(hr) || tex == NULL) {
         goto done;
      }
      memset(&td, 0, sizeof(td));
      tex->lpVtbl->GetDesc(tex, &td);
      step = "fmt";
      f = sx_find_fmt(td.Format);
      if (f == NULL) {
         snprintf(msg, sizeof(msg), "fmt=%u not in table", (unsigned)td.Format);
         hr = (HRESULT)0x80004005L;
         tex->lpVtbl->Release(tex);
         goto fail_msg;
      }
      step = "compare";
      if (sx_stage_cmp(dev, ctx, tex, f, &td, nhash ? hash : NULL, &fs, msg, sizeof(msg))) {
         hr = (HRESULT)0x80004005L;
         tex->lpVtbl->Release(tex);
         goto fail_msg;
      }
      ok = 1;
      tex->lpVtbl->Release(tex);
      goto done;
   fail_msg:
      /* msg 里已带 sub / px / 哈希或 fmt：关键行把它们带上，父进程原样写入 TEST 行 */
      if (fs != NULL) {
         step = fs;
      }
      printf("SHAREXCHILD %s FAIL step=%s %s fl=%s\n", name, step, msg, flname);
      if (d1) {
         d1->lpVtbl->Release(d1);
      }
      if (res) {
         res->lpVtbl->Release(res);
      }
      if (ctx) {
         ctx->lpVtbl->Release(ctx);
      }
      if (dev) {
         dev->lpVtbl->Release(dev);
      }
      return 1;
   }
done:
   if (ok) {
      printf("SHAREXCHILD %s PASS step=all hr=0x0 fl=%s\n", name, flname);
   } else {
      printf("SHAREXCHILD %s FAIL step=%s hr=0x%08lx fl=%s\n", name, step, (unsigned long)hr, flname);
   }
   if (d1) {
      d1->lpVtbl->Release(d1);
   }
   if (res) {
      res->lpVtbl->Release(res);
   }
   if (ctx) {
      ctx->lpVtbl->Release(ctx);
   }
   if (dev) {
      dev->lpVtbl->Release(dev);
   }
   return ok ? 0 : 1;
}


/* ---- -displayable：可显示分配的判据 -----------------------------------------------------------------
 * 能力位来自内核驱动的 DXGK_DRIVERCAPS.MiscCaps.DisplayableSupport（dxgkrnl 在用户态能力查询
 * 类型 77 合成 DisplayableSupported，运行时经 CheckFeatureSupport 交出）[推断]。三种格式仅有
 * B8G8R8A8 在内核能扫描（换算格式 21），另两种的可显示分配按普通共享的段 1 建——开发板上按
 * 内核 surf alloc 行的段号对照。 */
#define DISP_SIZE 64u

typedef struct {
   const char *name;   /* 判据项名（TEST disp_<name>） */
   DXGI_FORMAT fmt;
   unsigned bpp;       /* 每像素字节（行距步进用） */
   float clear[4];     /* ClearRenderTargetView 的颜色（各格式专有，取半精度 / 10 位能精确表示的值） */
} disp_fmt;

static const disp_fmt disp_fmts[] = {
   {"b8g8r8a8", DXGI_FORMAT_B8G8R8A8_UNORM, 4, {0x20 / 255.0f, 0x40 / 255.0f, 0x80 / 255.0f, 1.0f}},
   {"r16g16f", DXGI_FORMAT_R16G16B16A16_FLOAT, 8, {0.25f, 0.5f, 0.75f, 1.0f}},
   {"r10g10a2", DXGI_FORMAT_R10G10B10A2_UNORM, 4, {0.25f, 0.5f, 0.75f, 1.0f}},
};

/* EVENT 查询等 GPU 做完（Clear 交出去之前必须等完，打开方看不到创建方的读写点；5 s 作为最后的处理） */
static int
disp_wait_gpu(ID3D11Device *dev, ID3D11DeviceContext *ctx, HRESULT *last)
{
   D3D11_QUERY_DESC qd;
   ID3D11Query *q = NULL;
   DWORD t0;
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_EVENT;
   *last = S_OK;
   if (FAILED(dev->lpVtbl->CreateQuery(dev, &qd, &q)) || q == NULL) {
      *last = E_FAIL;
      return 0;
   }
   ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)q);
   ctx->lpVtbl->Flush(ctx);
   t0 = GetTickCount();
   for (;;) {
      BOOL done = FALSE;
      HRESULT hr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)q, &done, sizeof(done), 0);
      if (hr != S_FALSE) {
         q->lpVtbl->Release(q);
         *last = hr;
         return hr == S_OK;
      }
      if (GetTickCount() - t0 > 5000) {
         q->lpVtbl->Release(q);
         *last = S_FALSE;
         return 0;
      }
      Sleep(1);
   }
}

/* 打开侧的整张读回比对：staging Map 后按格式逐像素核对，容差 ±1 LSB；返回 0 = 全对，
 * 1 = 有坏像素（*bad 带首个坏像素的坐标与 got/want 的十六进制字节），2 = 读回失败（*last 带原因） */
static int
disp_compare(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const disp_fmt *f,
             unsigned *bx, unsigned *by, char *got, size_t gotn, char *want, size_t wantn, HRESULT *last)
{
   D3D11_TEXTURE2D_DESC td;
   D3D11_TEXTURE2D_DESC sd;
   D3D11_MAPPED_SUBRESOURCE m;
   ID3D11Texture2D *stg = NULL;
   HRESULT hr;
   unsigned x, y;
   tex->lpVtbl->GetDesc(tex, &td);
   sd = td;
   sd.Usage = D3D11_USAGE_STAGING;
   sd.BindFlags = 0;
   sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   sd.MiscFlags = 0;
   *last = S_OK;
   hr = dev->lpVtbl->CreateTexture2D(dev, &sd, NULL, &stg);
   if (FAILED(hr) || stg == NULL) {
      *last = hr;
      return 2;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)tex);
   hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(hr) || m.pData == NULL) {
      *last = hr;
      stg->lpVtbl->Release(stg);
      return 2;
   }
   for (y = 0; y < td.Height; y++) {
      const unsigned char *row = (const unsigned char *)m.pData + (size_t)y * m.RowPitch;
      for (x = 0; x < td.Width; x++) {
         const unsigned char *p = row + (size_t)x * f->bpp;
         int bad = 0;
         if (f->fmt == DXGI_FORMAT_B8G8R8A8_UNORM) {
            /* 内存序 B,G,R,A = RGBA(0x20,0x40,0x80,0xFF) */
            bad = p[0] != 0x80 || p[1] != 0x40 || p[2] != 0x20 || p[3] != 0xFF;
         } else if (f->fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) {
            /* 0.25/0.5/0.75/1.0 的半精度是 0x3400/0x3800/0x3A00/0x3C00，逐通道 ±1 LSB */
            const unsigned short w16[4] = { 0x3400, 0x3800, 0x3A00, 0x3C00 };
            for (unsigned c = 0; c < 4; c++) {
               unsigned short g16 = (unsigned short)(p[2 * c] | (p[2 * c + 1] << 8));
               if (g16 < (unsigned short)(w16[c] - 1) || g16 > (unsigned short)(w16[c] + 1)) {
                  bad = 1;
               }
            }
         } else { /* R10G10B10A2_UNORM：0.25/0.5/0.75 = 256/512/768，A = 3，逐通道 ±1 LSB */
            const unsigned g32 = (unsigned)(p[0] | (p[1] << 8) | (p[2] << 16) | (p[3] << 24));
            const unsigned r10 = g32 & 0x3FFu, g10 = (g32 >> 10) & 0x3FFu, b10 = (g32 >> 20) & 0x3FFu,
                           a2 = (g32 >> 30) & 0x3u;
            bad = r10 < 255u || r10 > 257u || g10 < 511u || g10 > 513u || b10 < 767u || b10 > 769u || a2 != 3u;
         }
         if (bad) {
            *bx = x;
            *by = y;
            snprintf(got, gotn, "%02x%02x%02x%02x %02x%02x%02x%02x", p[0], p[1], p[2], p[3],
                     f->bpp > 4 ? p[4] : 0, f->bpp > 4 ? p[5] : 0, f->bpp > 4 ? p[6] : 0, f->bpp > 4 ? p[7] : 0);
            if (f->fmt == DXGI_FORMAT_B8G8R8A8_UNORM) {
               snprintf(want, wantn, "8040 20ff");
            } else if (f->fmt == DXGI_FORMAT_R16G16B16A16_FLOAT) {
               snprintf(want, wantn, "0034 0038 003a 003c");
            } else {
               snprintf(want, wantn, "r10=256 g10=512 b10=768 a2=3");
            }
            ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
            stg->lpVtbl->Release(stg);
            return 1;
         }
      }
   }
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
   stg->lpVtbl->Release(stg);
   return 0;
}

/* 一个格式一项：主设备建 SHARED|NTHANDLE|DISPLAYABLE 纹理 → NT 句柄 → 第二个设备打开、清色、读回比对。
 * 单行纪律：正常打一条 `DISPLAYABLE <名> PASS|FAIL step=<步> hr=…`（坏像素另起一行），TEST 行由调用方
 * 的 count 出。 */
static void
disp_run_item(ID3D11Device *dev, const LUID *luid, const disp_fmt *f)
{
   D3D11_TEXTURE2D_DESC td;
   ID3D11Texture2D *tex = NULL;
   IDXGIResource1 *res = NULL;
   HANDLE sh = NULL;
   ID3D11Device *odev = NULL;
   ID3D11DeviceContext *octx = NULL;
   ID3D11Device1 *od1 = NULL;
   ID3D11Texture2D *otex = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   const char *step = "create";
   const char *flname = "none";
   const char *ostep = NULL;
   HRESULT hr = E_FAIL, hrl = S_OK;
   int ok = 0, made;

   memset(&td, 0, sizeof(td));
   td.Width = DISP_SIZE;
   td.Height = DISP_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = f->fmt;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE |
                  D3D11_RESOURCE_MISC_SHARED_DISPLAYABLE;
   hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &tex);
   if (FAILED(hr) || tex == NULL) {
      goto done;
   }
   step = "handle";
   hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&res);
   if (FAILED(hr) || res == NULL) {
      goto done;
   }
   hr = res->lpVtbl->CreateSharedHandle(res, NULL, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL, &sh);
   if (FAILED(hr) || sh == NULL) {
      goto done;
   }
   made = sx_child_device(luid, &odev, &octx, &flname, &ostep);
   if (made != 0) {
      step = "open_device";
      hr = E_FAIL;
      goto done;
   }
   step = "open";
   hr = odev->lpVtbl->QueryInterface(odev, &IID_ID3D11Device1, (void **)&od1);
   if (FAILED(hr) || od1 == NULL) {
      step = "qi_device1";
      goto done;
   }
   hr = od1->lpVtbl->OpenSharedResource1(od1, sh, &IID_ID3D11Texture2D, (void **)&otex);
   if (FAILED(hr) || otex == NULL) {
      goto done;
   }
   {
      D3D11_RENDER_TARGET_VIEW_DESC rv;
      memset(&rv, 0, sizeof(rv));
      rv.Format = f->fmt;
      rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
      step = "rtv";
      hr = odev->lpVtbl->CreateRenderTargetView(odev, (ID3D11Resource *)otex, &rv, &rtv);
      if (FAILED(hr) || rtv == NULL) {
         goto done;
      }
   }
   step = "clear";
   octx->lpVtbl->ClearRenderTargetView(octx, rtv, f->clear);
   if (!disp_wait_gpu(odev, octx, &hrl)) {
      hr = hrl;
      step = "wait";
      goto done;
   }
   {
      unsigned bx = 0, by = 0;
      char got[64], want[64];
      step = "readback";
      int cmp = disp_compare(odev, octx, otex, f, &bx, &by, got, sizeof(got), want, sizeof(want), &hrl);
      if (cmp == 2) {
         hr = hrl;
         goto done;
      }
      if (cmp == 1) {
         printf("    displayable %s bad px(%u,%u) got=%s want=%s\n", f->name, bx, by, got, want);
         hr = (HRESULT)0x80004005L; /* E_FAIL：读回不一致没有可报的 HRESULT */
         goto done;
      }
   }
   ok = 1;
done:
   printf("DISPLAYABLE %s %s step=%s hr=0x%08lx fl=%s\n", f->name, ok ? "PASS" : "FAIL", step,
          (unsigned long)hr, flname);
   if (rtv) {
      rtv->lpVtbl->Release(rtv);
   }
   if (otex) {
      otex->lpVtbl->Release(otex);
   }
   if (od1) {
      od1->lpVtbl->Release(od1);
   }
   if (octx) {
      octx->lpVtbl->Release(octx);
   }
   if (odev) {
      odev->lpVtbl->Release(odev);
   }
   if (sh) {
      CloseHandle(sh);
   }
   if (res) {
      res->lpVtbl->Release(res);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   count(ok, f->name);
}

/* -displayable 的编排：能力查询一项，然后三种格式各一项（DisplayableTexture=0 时三项 SKIP） */
static void
run_displayable(ID3D11Device *dev, const LUID *luid)
{
   D3D11_FEATURE_DATA_DISPLAYABLE disp;
   HRESULT hr;
   memset(&disp, 0, sizeof(disp));
   hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_DISPLAYABLE, &disp, sizeof(disp));
   if (SUCCEEDED(hr)) {
      printf("DisplayableTexture=%d SharedResourceTier=%d\n", (int)disp.DisplayableTexture,
             (int)disp.SharedResourceTier);
   } else {
      printf("DisplayableTexture=n/a (CheckFeatureSupport hr=0x%08lx)\n", (unsigned long)hr);
   }
   count(SUCCEEDED(hr), "disp_caps");
   if (SUCCEEDED(hr) && !disp.DisplayableTexture) {
      printf("    DisplayableTexture=0: the three texture items SKIP (the runtime says the adapter "
             "cannot scan out displayable textures)\n");
      for (unsigned i = 0; i < sizeof(disp_fmts) / sizeof(disp_fmts[0]); i++) {
         count_skip(disp_fmts[i].name);
      }
      return;
   }
   for (unsigned i = 0; i < sizeof(disp_fmts) / sizeof(disp_fmts[0]); i++) {
      disp_run_item(dev, luid, &disp_fmts[i]);
   }
}

/* ---- -window：窗口交换链的屏上判据 ------------------------------------------------------------------ */

#define WIN_SIZE 256u /* -dcomp 的窗口边长；-window 的缺省尺寸（g_win_w / g_win_h 的初值同它） */

static void win_adjust_rect(HWND hwnd, RECT *r); /* 定义在 win_dpi 之后 */

static LRESULT CALLBACK
win_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
   if (msg == WM_GETMINMAXINFO && g_win_size_given) {
      /* 系统缺省把窗口限制在屏幕大小：-winsize 1920x1080 在 1080p 屏上客户区会被压矮、交换链帧被拉伸。
       * 因此放宽最大尺寸，让客户区与交换链同尺寸（仅在给了 -winsize 时，缺省窗口不受影响）。
       * 外框按窗口自己的 DPI 算（win_adjust_rect）：per-monitor 感知时窗口所在显示器的 DPI 可能与系统 DPI 不同，
       * 按系统 DPI 算的边框偏小，最大尺寸会把客户区压小几个像素 */
      MINMAXINFO *mm = (MINMAXINFO *)lp;
      RECT r;
      r.left = 0;
      r.top = 0;
      r.right = (LONG)g_win_w;
      r.bottom = (LONG)g_win_h;
      win_adjust_rect(hwnd, &r);
      if (mm->ptMaxTrackSize.x < r.right - r.left) {
         mm->ptMaxTrackSize.x = r.right - r.left;
      }
      if (mm->ptMaxTrackSize.y < r.bottom - r.top) {
         mm->ptMaxTrackSize.y = r.bottom - r.top;
      }
      return 0;
   }
   if (msg == WM_CLOSE) {
      DestroyWindow(hwnd);
      return 0;
   }
   if (msg == WM_DESTROY) {
      PostQuitMessage(0);
      return 0;
   }
   return DefWindowProcA(hwnd, msg, wp, lp);
}

static void
win_pump(void)
{
   MSG msg;
   while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
      TranslateMessage(&msg);
      DispatchMessageA(&msg);
   }
}

/* -window、-dcomp 的画面是慢速渐变，下面两个限值保证任何参数组合都不会变成整窗突变或窗口连开连关。
 * 禁止放宽它们或写为频闪画面：闪烁会诱发光敏性癫痫，这是 P0 安全规则，见 docs/testing/display-safety.md。
 * 渐变每帧最多走满幅的 1/WIN_GRAD_MIN_STEPS：帧数少时仅画渐变的最后一段，最后一帧颜色不变（判据照用）。
 * 29 步与 -dcomp 缺省 30 帧相同，按每帧约 33 ms 满幅约 1 秒。 */
#define WIN_GRAD_MIN_STEPS 29u
/* 每个可见窗口至少显示这么久再撤：-dcomp 保持 0 秒或建交换链失败时，三个窗口会在一秒内连开连关，整窗反复闪 */
#define WIN_MIN_SHOW_MS 1000u

static LARGE_INTEGER g_win_shown_at; /* 当前窗口显示出来（取消 cloak）的时刻（QPC） */

/* 首帧之前客户区就要是深灰，避免整窗白闪（P0 安全规则，见 docs/testing/display-safety.md）。dwm 取得新窗口
 * 第一帧内容之前（电脑上约 0.3 s）客户区是白底，背景刷盖不住；放大到 1080p 就是深色桌面上整窗白一下。因此先
 * cloak 再显示，用窗口类的深灰背景刷擦一遍，DwmFlush 等 dwm 收下这一帧再取消 cloak，窗口出现时就是深灰。
 * dwmapi 动态取（同 dwm_settle），取不到或 cloak 失败时正常显示。最后记显示时刻，"至少显示 1 秒"从这里算。
 * DWMWA_CLOAK = 13 [SDK: um/dwmapi.h]、DwmFlush [SDK: um/dwmapi.h] */
static void
win_show_dark(HWND hwnd)
{
   typedef HRESULT(WINAPI * PFN_DWMSETATTR)(HWND h, DWORD attr, LPCVOID val, DWORD size);
   typedef HRESULT(WINAPI * PFN_DWMFLUSH)(void);
   HMODULE m = LoadLibraryA("dwmapi.dll");
   PFN_DWMSETATTR set_attr = m ? (PFN_DWMSETATTR)(void *)(uintptr_t)GetProcAddress(m, "DwmSetWindowAttribute") : NULL;
   PFN_DWMFLUSH flush = m ? (PFN_DWMFLUSH)(void *)(uintptr_t)GetProcAddress(m, "DwmFlush") : NULL;
   const BOOL on = TRUE, off = FALSE;
   const int cloaked = set_attr != NULL && SUCCEEDED(set_attr(hwnd, 13u /* DWMWA_CLOAK */, &on, (DWORD)sizeof(on)));
   ShowWindow(hwnd, SW_SHOW);
   UpdateWindow(hwnd);
   GdiFlush();
   if (cloaked) {
      if (flush != NULL) {
         flush();
      }
      set_attr(hwnd, 13u /* DWMWA_CLOAK */, &off, (DWORD)sizeof(off));
   }
   QueryPerformanceCounter(&g_win_shown_at);
}

/* 第 f 帧（0 起）的渐变位置，最后一帧恒为 1 */
static float
win_grad_t(uint32_t f, uint32_t frames)
{
   if (frames <= 1u) {
      return 1.0f;
   }
   if (frames - 1u >= WIN_GRAD_MIN_STEPS) {
      return (float)f / (float)(frames - 1u);
   }
   return 1.0f - (float)(frames - 1u - f) / (float)WIN_GRAD_MIN_STEPS;
}

/* 撤下窗口：不足 WIN_MIN_SHOW_MS 时边泵消息边等够，再隐藏。要在释放交换链与 DirectComposition 对象之前调：
 * 先释放的话窗口退回自己没画过的白底，等待期间整窗由品红变白；先隐藏则画面直接回到桌面 */
static void
win_retire(HWND hwnd)
{
   for (;;) {
      LARGE_INTEGER now;
      QueryPerformanceCounter(&now);
      if ((double)(now.QuadPart - g_win_shown_at.QuadPart) * 1000.0 / (double)g_qpf.QuadPart >= (double)WIN_MIN_SHOW_MS) {
         break;
      }
      win_pump();
      Sleep(20);
   }
   ShowWindow(hwnd, SW_HIDE);
   win_pump();
}

/* -window 每项的 Present 计时。GDI 读回路线下，D3D 用户态驱动在 Present 里映射后备缓冲、重打包、
 * StretchDIBits，都在调用线程上同步做，所以 Present 调用本身的耗时就是这一帧呈现的 CPU 代价。 */
typedef struct {
   uint32_t n;
   double sum_ms;
   double max_ms;
} win_ptime;

static HRESULT
win_present_timed(IDXGISwapChain *sc, win_ptime *pt)
{
   LARGE_INTEGER t0, t1;
   QueryPerformanceCounter(&t0);
   const HRESULT hr = sc->lpVtbl->Present(sc, 1, 0);
   QueryPerformanceCounter(&t1);
   const double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
   pt->n++;
   pt->sum_ms += ms;
   if (ms > pt->max_ms) {
      pt->max_ms = ms;
   }
   return hr;
}

/* 每项 TEST 行之前的一行。client 是窗口实际客户区（-winsize 大于屏幕时可看出有没有被系统压小） */
static void
win_present_report(const char *item, const win_ptime *pt, HWND hwnd)
{
   RECT cr;
   memset(&cr, 0, sizeof(cr));
   if (hwnd != NULL) {
      GetClientRect(hwnd, &cr);
   }
   if (pt->n != 0) {
      printf("    present_cpu   item=%s n=%u/%u avg=%.3f ms max=%.3f ms size=%ux%u client=%ldx%ld\n", item, pt->n,
             g_win_frames, pt->sum_ms / (double)pt->n, pt->max_ms, g_win_w, g_win_h, cr.right - cr.left,
             cr.bottom - cr.top);
   } else {
      printf("    present_cpu   item=%s n=0/%u avg=n/a max=n/a size=%ux%u client=%ldx%ld\n", item, g_win_frames, g_win_w,
             g_win_h, cr.right - cr.left, cr.bottom - cr.top);
   }
}

/* -window 的 BitBlt 模型一项也要屏上取点。这两个件定义在本函数之后（flip 两项先用），
 * 因此先声明。 */
static void dwm_settle(void);
static COLORREF screen_px(HWND hwnd, int cx, int cy);
static int rgb_near(COLORREF c, int r, int g, int b, int tol);
static int dpi_aware_per_monitor(DWORD *gle);

/* -window、-oneframe：建窗口之前设 per-monitor DPI 感知（同 -dflip、-hwfq）。不设时窗口所在显示器的缩放不是 100%，
 * DWM 把窗口放大，screen_px 的 ClientToScreen 给逻辑坐标，整屏 DC 的 GetPixel 却按物理像素取，两点落到客户区别处
 * （12-24 主显示器缩放 150% 时 bg 点落进了三角形）。设了之后窗口、交换链与取点都按物理像素，DWM 不放大窗口。
 * 进程级设置只能设一次：只在第一次调用时真的设并打印一行，之后回同一结果（-window 的 flip 两项再调不重复打印）。
 * 返回值同 dpi_aware_per_monitor：2 = per-monitor V2，1 = system，0 = 都没设成。退回 SetProcessDPIAware（system 感知，
 * 只有 Win10 1703 以前的系统会走到，现有板子与主机都不会）时窗口所在显示器的 DPI 与系统 DPI 不同仍会落偏；那时
 * 日志是 'window dpi system aware' 一行，取点行的 GetDpiForWindow 是系统 DPI（1607 以前取不到接口，打 0）。 */
static int
win_dpi_aware(void)
{
   static int done;
   static int lvl;
   if (!done) {
      DWORD gle = 0;
      done = 1;
      lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 2) {
         printf("    window dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)\n");
      } else if (lvl == 1) {
         printf("    window dpi system aware (SetProcessDPIAware fallback, gle=%lu)\n", (unsigned long)gle);
      } else {
         printf("    window dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }
   return lvl;
}

/* 窗口的 DPI（GetDpiForWindow，Win10 1607 起有；按名字取，取不到回 0）。per-monitor 感知时是窗口所在显示器的
 * DPI（100% 缩放 = 96），不感知时恒为 96。屏上取点那一行带上它，缩放不对一眼能看出来。 */
static unsigned
win_dpi(HWND hwnd)
{
   typedef UINT(WINAPI * PFN_GETDPIFORWINDOW)(HWND);
   static PFN_GETDPIFORWINDOW f;
   static int tried;
   if (!tried) {
      HMODULE u = GetModuleHandleA("user32.dll");
      tried = 1;
      f = u ? (PFN_GETDPIFORWINDOW)(void *)(uintptr_t)GetProcAddress(u, "GetDpiForWindow") : NULL;
   }
   return f != NULL && hwnd != NULL ? (unsigned)f(hwnd) : 0u;
}

/* 把客户区矩形 *r 扩成 WS_OVERLAPPEDWINDOW 窗口的外框，按窗口 hwnd 自己的 DPI 算：AdjustWindowRectExForDpi
 * （Win10 1607 起有；按名字取）配 win_dpi(hwnd)。不感知 DPI 或 system 感知时窗口的 DPI 就是系统 DPI，结果与
 * AdjustWindowRect 相同；只有 per-monitor 感知、窗口所在显示器的 DPI 与系统 DPI 不同时才不一样。取不到接口、
 * 窗口 DPI 为 0 或调用失败时退回 AdjustWindowRect（按系统 DPI）。 */
static void
win_adjust_rect(HWND hwnd, RECT *r)
{
   typedef BOOL(WINAPI * PFN_ADJUSTFORDPI)(LPRECT, DWORD, BOOL, DWORD, UINT);
   static PFN_ADJUSTFORDPI f;
   static int tried;
   const RECT in = *r;
   const unsigned dpi = win_dpi(hwnd);
   if (!tried) {
      HMODULE u = GetModuleHandleA("user32.dll");
      tried = 1;
      f = u ? (PFN_ADJUSTFORDPI)(void *)(uintptr_t)GetProcAddress(u, "AdjustWindowRectExForDpi") : NULL;
   }
   if (f != NULL && dpi != 0u && f(r, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi)) {
      return;
   }
   *r = in;
   AdjustWindowRect(r, WS_OVERLAPPEDWINDOW, FALSE);
}

/* 把还没显示的窗口的客户区校成 w x h。AdjustWindowRect 按进程的系统 DPI 算边框；设了 per-monitor 感知之后，
 * 窗口所在显示器的 DPI 与系统 DPI 不同时（登录之后换过主显示器或缩放），实际边框与算的不一样，客户区就不是
 * w x h。按实际的客户区与外框之差补一次；相同时什么也不做。 */
static void
win_fit_client(HWND hwnd, uint32_t w, uint32_t h)
{
   RECT cr, wr;
   if (!GetClientRect(hwnd, &cr) || !GetWindowRect(hwnd, &wr)) {
      return;
   }
   if (cr.right - cr.left == (LONG)w && cr.bottom - cr.top == (LONG)h) {
      return;
   }
   SetWindowPos(hwnd, NULL, 0, 0, (wr.right - wr.left) + ((LONG)w - (cr.right - cr.left)),
                (wr.bottom - wr.top) + ((LONG)h - (cr.bottom - cr.top)), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
}

/* 屏上取点期望值的一个通道。r10 = 0（后备缓冲是 8 位两族）时按 8 位换算：
 * (int)(v × 255 + 0.5)。r10 = 1（-10bit，后备缓冲是 R10G10B10A2_UNORM）时通道先按后备缓冲的存法量化到
 * 10 位（v10 = round(v × 1023)），再按 10 位缩 8 位的规则换算（v8 = round(v10 × 255 ÷ 1023)，A2 不进判据）。
 * 这与用户态 CPU 读回的转换是同一条规则，GPU 拷贝与 CPU 读回两条路线的像素因此应逐个相同。 */
static int
win_expect8(float v, int r10)
{
   if (!r10) {
      return (int)(v * 255.0f + 0.5f);
   }
   const int v10 = (int)(v * 1023.0f + 0.5f);
   return (int)((double)v10 * 255.0 / 1023.0 + 0.5);
}

/* win_expect8 的单测：传入 -window 最后一帧的两种颜色（t=1 时三角 = (0,1,0.6)、背景 = (1,0,0.3)），
 * 与手算值比：量化到 10 位是 (0,1023,614) / (1023,0,307)，缩成 8 位是 (0,255,153) / (255,0,77)。
 * 全对才打印 ok；仅打印一行，不进判据（RESULT 的 pass 数保持不变）。 */
static void
win_expect8_selfcheck(void)
{
   const int tr = win_expect8(0.0f, 1), tg = win_expect8(1.0f, 1), tb = win_expect8(0.6f, 1);
   const int br = win_expect8(1.0f, 1), bg = win_expect8(0.0f, 1), bb = win_expect8(0.3f, 1);
   const int ok = tr == 0 && tg == 255 && tb == 153 && br == 255 && bg == 0 && bb == 77;
   printf("    10bit expect check: tri -> %d,%d,%d (want 0,255,153) bg -> %d,%d,%d (want 255,0,77): %s\n", tr, tg,
          tb, br, bg, bb, ok ? "ok" : "MISMATCH");
}

/* -window [frames] [holdsec]：开一个 256x256 普通窗口，在选中的适配器上建 BitBlt 模型交换链
 * （B8G8R8A8、2 缓冲、DISCARD——NO_REDIRECTION 时退回 CPU 可见交换链形态），每帧换
 * 清屏色 + 用现成的画三角件在左上 1/4 视口画一个三角 + Present(1,0)，逐帧记 hr，失败早停；
 * 最后一帧后等 dwm 合成，从整屏 DC 读左上 1/4 中心与右下 1/4 中心，与最后一帧的颜色比（±4）作判据；
 * 再保持窗口 holdsec 秒（缺省 5）供截图，同时经 GetDC(hwnd) 读两点作参考（不计 PASS）。
 * 判据项：window_create / swapchain / window_frames。电脑与开发板同一段代码。 */
static void
run_window(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   HWND hwnd = NULL;
   IDXGISwapChain *sc = NULL;
   ID3D11Texture2D *bb = NULL;
   ID3D11RenderTargetView *bb_rtv = NULL;
   kit_t k;
   int ks = -1;
   int ok_frames = 0;
   int screen_ok = 0;
   int hang_sent = 0;        /* -winhang：挂死的 draw 已经提交 */
   int hang_counted = 0;     /* -winhang：win_hang 一项已经出了 TEST 行 */
   uint32_t after_hang = 0;  /* -winhang：挂死那一帧之后又交成的帧数 */
   HRESULT rr = S_OK;        /* -winhang：最近一次 GetDeviceRemovedReason */
   ID3D11Query *hang_q = NULL; /* -winhang：挂死那一帧 Present 之后的 EVENT 查询；完成即那一帧的作业结束（执行完或被丢弃） */
   double hang_t0 = 0.0;     /* -winhang：挂死那一帧调 Present 的时刻 */
   double recover_ms = -1.0; /* -winhang：从 hang_t0 到 EVENT 查询完成或查到设备被移除的毫秒数；-1 = 没有恢复 */
   double hang_max_present = 0.0; /* -winhang：从挂死那一帧到恢复为止最长的一次 Present（毫秒） */
   float last_tri[3] = { 0.0f, 0.0f, 0.0f };
   float last_bg[3] = { 0.0f, 0.0f, 0.0f };
   win_ptime pt;
   static char wname[48]; /* step_begin 只存指针（崩溃取证用），名字要活到进程结束 */

   memset(&k, 0, sizeof(k));
   memset(&pt, 0, sizeof(pt));

   if (g_win_r10) {
      /* -10bit 单测先运行，后面任何一步失败也能看到换算函数的对错。 */
      win_expect8_selfcheck();
   }
   win_dpi_aware(); /* 建窗口之前：屏上取点按物理像素（见该函数注释） */

   snprintf(wname, sizeof(wname), "window: %ux%u window", g_win_w, g_win_h); /* 窗口名：宽 x 高 */
   step_begin(wname);
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      /* 深灰背景刷（DKGRAY_BRUSH = 404040）：首帧之前客户区是深灰而不是白底，避免整窗白闪
       * （P0 安全规则，见 docs/testing/display-safety.md）；win_open 注册同一个类，两处保持一致 */
      wc.hbrBackground = (HBRUSH)GetStockObject(DKGRAY_BRUSH);
      wc.lpszClassName = "d3d11probe-window";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      RECT r;
      r.left = 0;
      r.top = 0;
      r.right = (LONG)g_win_w;
      r.bottom = (LONG)g_win_h;
      AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
      /* WS_EX_TOPMOST + 固定在 (64,64)：计划任务起的进程无法取得前台，普通窗口会被
       * 计划任务自己的 cmd 控制台或别的窗口盖住；Linkr 截图要稳定看得到、知道去哪看 */
      hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-window", "d3d11probe -window", WS_OVERLAPPEDWINDOW, 64, 64,
                             r.right - r.left, r.bottom - r.top, NULL, NULL, hi, NULL);
      if (hwnd != NULL) {
         win_fit_client(hwnd, g_win_w, g_win_h); /* 显示之前校客户区，不出现可见的尺寸变化 */
         win_show_dark(hwnd);
         win_pump();
         step_ok();
      } else {
         step_fail("CreateWindowEx failed");
         printf("    gle=%lu\n", (unsigned long)GetLastError());
      }
   }
   count(hwnd != NULL, "window_create");
   if (hwnd == NULL) {
      goto done;
   }

   step_begin(g_win_r10 ? "swapchain (R10G10B10A2, 2 buffers, DISCARD, BitBlt model)"
                        : "swapchain (B8G8R8A8, 2 buffers, DISCARD, BitBlt model)");
   {
      IDXGIDevice *dxdev = NULL;
      IDXGIAdapter *ad = NULL;
      IDXGIFactory *fac = NULL;
      HRESULT hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
      if (SUCCEEDED(hr) && dxdev != NULL) {
         hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
      }
      if (SUCCEEDED(hr) && ad != NULL) {
         hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
      }
      if (SUCCEEDED(hr) && fac != NULL) {
         DXGI_SWAP_CHAIN_DESC sd;
         memset(&sd, 0, sizeof(sd));
         sd.BufferDesc.Width = g_win_w;
         sd.BufferDesc.Height = g_win_h;
         /* -10bit 时 BitBlt 项的后备缓冲用 10 位色深（开发板上 ANGLE 建交换链就是这个格式），
          * 其余字段不变；flip 两项仍走 B8G8R8A8 */
         sd.BufferDesc.Format = g_win_r10 ? DXGI_FORMAT_R10G10B10A2_UNORM : DXGI_FORMAT_B8G8R8A8_UNORM;
         sd.SampleDesc.Count = 1;
         sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
         sd.BufferCount = 2;
         sd.OutputWindow = hwnd;
         sd.Windowed = TRUE;
         sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
         hr = fac->lpVtbl->CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc);
      }
      if (SUCCEEDED(hr) && sc != NULL) {
         hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
      }
      if (SUCCEEDED(hr) && bb != NULL) {
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &bb_rtv);
      }
      if (fac != NULL) {
         fac->lpVtbl->Release(fac);
      }
      if (ad != NULL) {
         ad->lpVtbl->Release(ad);
      }
      if (dxdev != NULL) {
         dxdev->lpVtbl->Release(dxdev);
      }
      if (SUCCEEDED(hr) && sc != NULL && bb_rtv != NULL) {
         step_ok();
      } else {
         step_fail("device->adapter->factory / CreateSwapChain / GetBuffer / RTV failed");
         printf("    hr=0x%08lx\n", (unsigned long)hr);
      }
   }
   count(sc != NULL && bb_rtv != NULL, "swapchain");
   if (sc == NULL || bb_rtv == NULL) {
      goto done;
   }

   /* 现成的画三角件：vs_full（SV_VertexID 全屏三角）+ ps_color（常量缓冲取色）+ CULL_NONE。
    * 件里的 64x64 rt/rtv 不用（本模式画到交换链后备缓冲）。 */
   ks = kit_ready(&k, dev, ctx);
   if (ks <= 0) {
      count_skip("window_frames");
      goto done;
   }

   /* 核对：画三角的视口只占左上四分之一（128x128 @ 0,0）——vs_full 是盖满视口的全屏三角，视口取满
    * 时整窗只剩三角色、清屏色看不见，也看不出上下 / 左右翻转。现在截图应是：左上 1/4 = 三角色、
    * 其余 3/4 = 清屏色；三角块运行到左下 = 读回 / DIB 行序（biHeight 符号）反了。
    * 画面生成处：背景由绿慢慢变品红、三角由品红慢慢变绿青，最后一帧颜色与前面各帧不同，取色能证明最后一帧上了屏；
    * 渐变速度由 win_grad_t 限制。禁止写为按帧换色等频闪画面（光敏性癫痫，P0 安全规则），见 docs/testing/display-safety.md */
   step_begin("window frames: clear + triangle (top-left quarter) + Present(1,0)");
   for (uint32_t f = 0; f < g_win_frames; f++) {
      float t = win_grad_t(f, g_win_frames);
      const float bg[4] = { t, 1.0f - t, 0.3f, 1.0f };
      last_bg[0] = bg[0];
      last_bg[1] = bg[1];
      last_bg[2] = bg[2];
      last_tri[0] = 1.0f - t;
      last_tri[1] = t;
      last_tri[2] = 0.6f;
      D3D11_VIEWPORT vp;
      vp.TopLeftX = 0.0f;
      vp.TopLeftY = 0.0f;
      vp.Width = (float)(g_win_w / 2);
      vp.Height = (float)(g_win_h / 2);
      vp.MinDepth = 0.0f;
      vp.MaxDepth = 1.0f;
      ctx->lpVtbl->ClearRenderTargetView(ctx, bb_rtv, bg);
      ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &bb_rtv, NULL);
      ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
      ctx->lpVtbl->RSSetState(ctx, k.rs);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->IASetInputLayout(ctx, NULL);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 0, NULL, NULL, NULL);
      ctx->lpVtbl->VSSetShader(ctx, k.vs_full, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, k.ps_color, NULL, 0);
      ctx->lpVtbl->PSSetConstantBuffers(ctx, 0, 1, &k.cb);
      cb_write(&k, last_tri[0], last_tri[1], last_tri[2], 1.0f, 0);
      ctx->lpVtbl->Draw(ctx, 3, 0);
      const int hang_frame = g_winhang && f == g_winhang_at;
      if (hang_frame) {
         /* 挂死的三角与本帧三角同色同位置：它若被执行完，画面与普通一帧相同；被作业超时杀掉时这一帧可能
          * 不上屏，窗口停在上一帧。两种情况都没有整窗的颜色突变。 */
         printf("    win hang: frame %u adds a hang draw (ps_hang, loop bound 0xFFFFFFFF) before Present\n", f + 1);
         fflush(stdout);
         cb_write(&k, last_tri[0], last_tri[1], last_tri[2], 1.0f, 0xFFFFFFFFu);
         ctx->lpVtbl->PSSetShader(ctx, k.ps_hang, NULL, 0);
         ctx->lpVtbl->Draw(ctx, 3, 0);
         hang_sent = 1;
         hang_t0 = now_ms();
      }
      const double sum_before = pt.sum_ms;
      HRESULT hr = win_present_timed(sc, &pt);
      printf("    win frame %3u/%u Present hr=0x%08lx\n", f + 1, g_win_frames, (unsigned long)hr);
      if (hang_frame) {
         /* EVENT 查询排在挂死的 draw 与这一帧的呈现拷贝之后：它完成时，这一帧的作业已经结束 */
         D3D11_QUERY_DESC qd = { D3D11_QUERY_EVENT, 0 };
         const HRESULT qhr = dev->lpVtbl->CreateQuery(dev, &qd, &hang_q);
         if (SUCCEEDED(qhr) && hang_q != NULL) {
            ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)hang_q);
            ctx->lpVtbl->Flush(ctx);
         } else {
            hang_q = NULL;
            printf("    win hang: CreateQuery(EVENT) failed hr=0x%08lx; recovery is timed by device removal only\n",
                   (unsigned long)qhr);
         }
      }
      if (hang_sent && recover_ms < 0.0 && pt.sum_ms - sum_before > hang_max_present) {
         hang_max_present = pt.sum_ms - sum_before;
      }
      win_pump();
      Sleep(16);
      if (hang_sent) {
         /* 挂死那一帧及其后各帧：查设备是否被移除（口径同 -hang 的 hang_removed） */
         rr = dev->lpVtbl->GetDeviceRemovedReason(dev);
         if (recover_ms < 0.0 && rr == S_OK && hang_q != NULL) {
            BOOL done = FALSE;
            if (ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)hang_q, &done, sizeof(done), 0) == S_OK) {
               recover_ms = now_ms() - hang_t0;
               printf("    win hang: recovered at frame %u: the hang frame's GPU work ended %.0f ms after its Present "
                      "was called; longest Present since then %.0f ms\n",
                      f + 1, recover_ms, hang_max_present);
            }
         }
         if (recover_ms < 0.0 && rr != S_OK) {
            recover_ms = now_ms() - hang_t0;
            printf("    win hang: recovered at frame %u: device removal seen %.0f ms after the hang frame's Present "
                   "was called; longest Present since then %.0f ms\n",
                   f + 1, recover_ms, hang_max_present);
         }
         if (FAILED(hr) || rr != S_OK) {
            printf("    win hang: stop at frame %u: Present hr=0x%08lx, GetDeviceRemovedReason=0x%08lx (%s)\n", f + 1,
                   (unsigned long)hr, (unsigned long)rr, removed_reason_name(rr));
            g_win_removed = rr != S_OK;
            if (removed_by_hang(rr)) {
               printf("    win hang: device removed as expected after a hang; frames stop, the window keeps its "
                      "last frame\n");
            } else {
               step_fail(rr != S_OK ? "device removed after the hang draw with an unexpected reason"
                                    : "Present returned a failure HRESULT after the hang draw (device not removed)");
            }
            goto frames_out;
         }
         if (!hang_frame) {
            after_hang++;
         }
      }
      if (FAILED(hr)) {
         step_fail("Present returned a failure HRESULT (early stop)");
         goto frames_out;
      }
   }
   if (hang_sent && recover_ms < 0.0) {
      /* 其余帧在内核放掉挂死的作业之前已经交完：判据给恢复留 10000 ms，按 50 ms 继续查 EVENT 查询与
       * 设备移除，直到恢复或距挂死那一帧调 Present 超过 10000 ms；期间继续泵消息，窗口保持响应。 */
      printf("    win hang: all frames presented before recovery; polling up to 10000 ms after the hang frame's "
             "Present\n");
      while (recover_ms < 0.0 && now_ms() - hang_t0 <= 10000.0) {
         win_pump();
         Sleep(50);
         rr = dev->lpVtbl->GetDeviceRemovedReason(dev);
         if (rr != S_OK) {
            recover_ms = now_ms() - hang_t0;
            printf("    win hang: recovered after the last frame: device removal seen %.0f ms after the hang "
                   "frame's Present was called; longest Present since then %.0f ms\n",
                   recover_ms, hang_max_present);
            printf("    win hang: stop after the last frame: GetDeviceRemovedReason=0x%08lx (%s)\n",
                   (unsigned long)rr, removed_reason_name(rr));
            g_win_removed = 1;
            if (removed_by_hang(rr)) {
               printf("    win hang: device removed as expected after a hang; the window keeps its last frame\n");
            } else {
               step_fail("device removed after the hang draw with an unexpected reason");
            }
            goto frames_out;
         }
         BOOL done = FALSE;
         if (hang_q != NULL &&
             ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)hang_q, &done, sizeof(done), 0) == S_OK) {
            recover_ms = now_ms() - hang_t0;
            printf("    win hang: recovered after the last frame: the hang frame's GPU work ended %.0f ms after "
                   "its Present was called; longest Present since then %.0f ms\n",
                   recover_ms, hang_max_present);
         }
      }
   }
   ok_frames = 1;
   step_ok();
frames_out:
   win_present_report("window_frames", &pt, hwnd);
   /* 判据是屏上取点。最后一帧交出、dwm 合成之后，从整屏 DC 读左上 1/4 中心（三角色）与
    * 右下 1/4 中心（清屏色）；读的是屏幕上的像素，不是交换链缓冲。期望色取最后一帧实际画的内容（±4）。 */
   if (ok_frames) {
      const int tri_x = (int)(g_win_w / 4), tri_y = (int)(g_win_h / 4);
      const int bg_x = (int)(g_win_w * 3 / 4), bg_y = (int)(g_win_h * 3 / 4);
      /* 期望值经 win_expect8 换算；-10bit 时按 10 位缩 8 位的规则（见该函数注释） */
      const int tr = win_expect8(last_tri[0], g_win_r10), tg = win_expect8(last_tri[1], g_win_r10),
                tb = win_expect8(last_tri[2], g_win_r10);
      const int br = win_expect8(last_bg[0], g_win_r10), bgc = win_expect8(last_bg[1], g_win_r10),
                bbc = win_expect8(last_bg[2], g_win_r10);
      COLORREF c1, c2;

      step_begin("window: screen pixels after DWM composition");
      dwm_settle();
      c1 = screen_px(hwnd, tri_x, tri_y);
      c2 = screen_px(hwnd, bg_x, bg_y);
      printf("(tri want ~%d,%d,%d bg want ~%d,%d,%d, tol 4) ", tr, tg, tb, br, bgc, bbc);
      if (c1 != CLR_INVALID && c2 != CLR_INVALID) {
         printf("screen px tri(%d,%d) = %u,%u,%u; bg(%d,%d) = %u,%u,%u", tri_x, tri_y, GetRValue(c1), GetGValue(c1),
                GetBValue(c1), bg_x, bg_y, GetRValue(c2), GetGValue(c2), GetBValue(c2));
      } else {
         printf("screen px readback: CLR_INVALID");
      }
      printf("; GetDpiForWindow=%u", win_dpi(hwnd)); /* 96 = 100%；0 = 取不到这个接口 */
      screen_ok = rgb_near(c1, tr, tg, tb, 4) && rgb_near(c2, br, bgc, bbc, 4);
      if (screen_ok) {
         step_ok();
      } else {
         step_fail("screen colors do not match the last frame (bitblt content not on screen?)");
      }
   }
   if (g_win_removed) {
      count_skip("window_frames"); /* -winhang 之后设备被移除，最后一帧不是本项画完的那一帧 */
   } else {
      count(ok_frames && screen_ok, "window_frames");
   }
   if (g_winhang) {
      /* 两种结局：removed = 设备被移除；continued = 设备没有被移除、其余帧都交成。continued 时挂死的作业
       * 不可能执行完，只能是被内核丢弃；之后各帧若也被丢弃而没有报告，最后一帧不会上屏，所以要求屏上取点
       * 相符。两种结局都要求挂死那一帧在 10000 ms 内恢复（EVENT 查询完成或查到移除）。 */
      const uint32_t after_total = g_win_frames - g_winhang_at - 1u;
      const char *outcome = g_win_removed ? "removed" : (ok_frames ? "continued" : "stopped");
      char rec[24];
      if (recover_ms >= 0.0) {
         snprintf(rec, sizeof(rec), "%.0f", recover_ms);
      } else {
         snprintf(rec, sizeof(rec), "none");
      }
      printf("    win_hang result: hang draw %s at frame %u, %u of %u frames presented after it, "
             "GetDeviceRemovedReason=0x%08lx (%s), outcome=%s recover_ms=%s max_present_ms=%.0f\n",
             hang_sent ? "submitted" : "not submitted", g_winhang_at + 1u, after_hang, after_total,
             (unsigned long)rr, removed_reason_name(rr), outcome, rec, hang_max_present);
      const int in_time = recover_ms >= 0.0 && recover_ms <= 10000.0;
      count(hang_sent && in_time && ((g_win_removed && removed_by_hang(rr)) || (!g_win_removed && ok_frames && screen_ok)),
            "win_hang");
      hang_counted = 1;
   }

   /* 保持窗口供 Linkr 截图；顺带泵消息（窗口要活着）。-winhang 之后设备被移除时同样保持，窗口停在最后一帧 */
   if (ok_frames || g_win_removed) {
      step_begin("hold window for screenshots");
      printf("(%u ms) ", g_win_hold_ms);
      /* stdout 重定向到文件时是全缓冲，不冲的话这一行要到进程退出才落盘；冲掉后调用方可以
       * 轮询输出文件里的 "hold window for screenshots" 再拍 Linkr */
      fflush(stdout);
      for (uint32_t waited = 0; waited < g_win_hold_ms; waited += 50) {
         win_pump();
         Sleep(50);
      }
      step_ok();
      HDC hdc = GetDC(hwnd);
      if (hdc != NULL) {
         /* 参考信息，不计 PASS：GetDC(hwnd) 读的是窗口自己的 GDI 位图（Blt 模型下由驱动的 GDI 重定向更新，
          * GPU 交帧路线下可能不再更新），只作对照。判据是上面的整屏取点。 */
         struct {
            char name[40];
            int x, y;
            const float *want;
         } pts[2];
         char at[24];
         pts[0].x = (int)(g_win_w / 4);
         pts[0].y = (int)(g_win_h / 4);
         pts[0].want = last_tri;
         pts[1].x = (int)(g_win_w * 3 / 4);
         pts[1].y = (int)(g_win_h * 3 / 4);
         pts[1].want = last_bg;
         /* 名字按坐标拼（坐标段左对齐占 9 列） */
         snprintf(at, sizeof(at), "(%d,%d)", pts[0].x, pts[0].y);
         snprintf(pts[0].name, sizeof(pts[0].name), "tri  top-left    %-9s", at);
         snprintf(at, sizeof(at), "(%d,%d)", pts[1].x, pts[1].y);
         snprintf(pts[1].name, sizeof(pts[1].name), "bg   bottom-right%-9s", at);
         for (int i = 0; i < 2; i++) {
            COLORREF c = GetPixel(hdc, pts[i].x, pts[i].y);
            if (c != CLR_INVALID) {
               /* 参考行的期望值与判据同一条换算（win_expect8） */
               printf("    GDI px %s R,G,B = %u,%u,%u (want ~%u,%u,%u; reference only)\n", pts[i].name, GetRValue(c),
                      GetGValue(c), GetBValue(c), (unsigned)win_expect8(pts[i].want[0], g_win_r10),
                      (unsigned)win_expect8(pts[i].want[1], g_win_r10), (unsigned)win_expect8(pts[i].want[2], g_win_r10));
            } else {
               printf("    GDI px %s readback: CLR_INVALID (reference only)\n", pts[i].name);
            }
         }
         ReleaseDC(hwnd, hdc);
      }
   }

done:
   if (g_winhang && !hang_counted) {
      count_skip("win_hang"); /* 窗口、交换链或着色器件没建成，没有走到挂死那一帧 */
   }
   if (hang_q != NULL) {
      hang_q->lpVtbl->Release(hang_q);
   }
   if (hwnd != NULL) {
      win_retire(hwnd);
   }
   if (bb_rtv != NULL) {
      bb_rtv->lpVtbl->Release(bb_rtv);
   }
   if (bb != NULL) {
      bb->lpVtbl->Release(bb);
   }
   if (sc != NULL) {
      sc->lpVtbl->Release(sc);
   }
   if (ks == 1) {
      kit_free(&k);
   }
   if (hwnd != NULL) {
      DestroyWindow(hwnd);
      win_pump();
   }
}


/* ---- -window 的 flip 模型两项 + -donotwait ---------------------------------------------------------- */

/* 开一个 w x h（客户区）置顶窗口（位置与样式同 run_window）；失败返回 NULL。-dcomp 固定 256x256，
 * -window 的 flip 两项按 -winsize。-oneframe、-dcomp、-longwin 也经这里开窗口，win_fit_client 对它们
 * 同样生效：只在窗口所在显示器的 DPI 与系统 DPI 不同、客户区因此不是 w x h 时才改尺寸，且在显示之前，
 * 看不到尺寸变化 */
static HWND
win_open(const char *title, uint32_t w, uint32_t h)
{
   WNDCLASSEXA wc;
   HINSTANCE hi = GetModuleHandleA(NULL);
   RECT r;
   HWND hwnd;
   memset(&wc, 0, sizeof(wc));
   wc.cbSize = sizeof(wc);
   wc.style = CS_OWNDC;
   wc.lpfnWndProc = win_wndproc;
   wc.hInstance = hi;
   wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
   /* 深灰背景刷：首帧之前不是白底，避免整窗白闪（P0 安全规则，见 docs/testing/display-safety.md）；
    * 与 run_window 注册的同一个类保持一致 */
   wc.hbrBackground = (HBRUSH)GetStockObject(DKGRAY_BRUSH);
   wc.lpszClassName = "d3d11probe-window";
   RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
   r.left = 0;
   r.top = 0;
   r.right = (LONG)w;
   r.bottom = (LONG)h;
   AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
   hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-window", title, WS_OVERLAPPEDWINDOW, 64, 64, r.right - r.left,
                          r.bottom - r.top, NULL, NULL, hi, NULL);
   if (hwnd != NULL) {
      win_fit_client(hwnd, w, h); /* 显示之前校客户区（per-monitor 感知时边框可能与算的不同），见该函数注释 */
      win_show_dark(hwnd);
      win_pump();
   }
   return hwnd;
}

/* 最后一帧交出之后等 DWM 把它合成出来再去屏上取色：DwmFlush 几次（取不到 dwmapi 就只睡） */
static void
dwm_settle(void)
{
   static HRESULT(WINAPI * flush)(void);
   static int tried;
   if (!tried) {
      HMODULE m = LoadLibraryA("dwmapi.dll");
      tried = 1;
      if (m) {
         flush = (HRESULT(WINAPI *)(void))(void *)(uintptr_t)GetProcAddress(m, "DwmFlush");
      }
   }
   for (int i = 0; i < 3; i++) {
      if (flush) {
         flush();
      }
      win_pump();
      Sleep(50);
   }
}

/* 客户区 (cx,cy) 在屏上的颜色：取整屏 DC（DWM 合成之后的结果，flip 模型的帧也在里面；GetDC(hwnd) 读的是
 * 窗口自己的 GDI 重定向位图，flip 模型不更新它，所以不能拿来判）。窗口置顶、不被遮。失败 CLR_INVALID。 */
static COLORREF
screen_px(HWND hwnd, int cx, int cy)
{
   POINT p;
   COLORREF c;
   HDC sdc;
   p.x = cx;
   p.y = cy;
   ClientToScreen(hwnd, &p);
   sdc = GetDC(NULL);
   if (sdc == NULL) {
      return CLR_INVALID;
   }
   c = GetPixel(sdc, p.x, p.y);
   ReleaseDC(NULL, sdc);
   return c;
}

static int
rgb_near(COLORREF c, int r, int g, int b, int tol)
{
   if (c == CLR_INVALID) {
      return 0;
   }
   return abs((int)GetRValue(c) - r) <= tol && abs((int)GetGValue(c) - g) <= tol && abs((int)GetBValue(c) - b) <= tol;
}

/* flip 模型窗口一项（窗口里 flip 模型应用走 PresentCb）：eff =
 * FLIP_SEQUENTIAL 或 FLIP_DISCARD，其余同 -window（256x256 置顶窗口、B8G8R8A8、2 缓冲、每帧清屏
 * 色 + 左上 1/4 视口画三角 + Present(1,0)；flip 模型每帧要重新 OMSetRenderTargets）。判据：每帧 Present
 * 成功，且最后一帧交出、dwm 合成之后，屏上左上 1/4 中心 = 三角色 RGB(0,255,153)、右下 1/4 中心 = 清屏色
 * RGB(255,0,76)（容差 ±4；Blt 项把 GDI 读回当参考，这里计 PASS/FAIL）。
 * 着色器编译失败 SKIP；其余任何一步失败（含建 flip 交换链被拒）判 FAIL，打印 hr。 */
static void
run_window_flip(ID3D11Device *dev, ID3D11DeviceContext *ctx, DXGI_SWAP_EFFECT eff, const char *item)
{
   HWND hwnd = NULL;
   IDXGISwapChain *sc = NULL;
   ID3D11Texture2D *bb = NULL;
   ID3D11RenderTargetView *bb_rtv = NULL;
   kit_t k;
   int ks = -1;
   int frames_ok = 0;
   int pass = 0;
   int skip = 0;
   HRESULT hr = S_OK;
   const char *what = "";
   char sname[96];
   float last_tri[3] = { 0.0f, 0.0f, 0.0f };
   float last_bg[3] = { 0.0f, 0.0f, 0.0f };
   win_ptime pt;

   memset(&k, 0, sizeof(k));
   memset(&pt, 0, sizeof(pt));

   win_dpi_aware(); /* 建窗口之前；-window 已在 Blt 一项设过，这里只回同一结果、不再打印 */
   snprintf(sname, sizeof(sname), "flip window: %s", item);
   step_begin(sname);
   hwnd = win_open(item, g_win_w, g_win_h);
   if (hwnd == NULL) {
      what = "CreateWindowEx";
      hr = HRESULT_FROM_WIN32(GetLastError());
      step_fail("CreateWindowEx failed");
      goto out;
   }
   {
      IDXGIDevice *dxdev = NULL;
      IDXGIAdapter *ad = NULL;
      IDXGIFactory *fac = NULL;
      what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
      hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
      if (SUCCEEDED(hr) && dxdev != NULL) {
         hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
      }
      if (SUCCEEDED(hr) && ad != NULL) {
         hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
      }
      if (SUCCEEDED(hr) && fac != NULL) {
         DXGI_SWAP_CHAIN_DESC sd;
         memset(&sd, 0, sizeof(sd));
         sd.BufferDesc.Width = g_win_w;
         sd.BufferDesc.Height = g_win_h;
         sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
         sd.SampleDesc.Count = 1;
         sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
         sd.BufferCount = 2;
         sd.OutputWindow = hwnd;
         sd.Windowed = TRUE;
         sd.SwapEffect = eff;
         what = "CreateSwapChain (flip model)";
         hr = fac->lpVtbl->CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc);
      }
      if (SUCCEEDED(hr) && sc != NULL) {
         what = "GetBuffer(0)";
         hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
      }
      if (SUCCEEDED(hr) && bb != NULL) {
         what = "CreateRenderTargetView";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &bb_rtv);
      }
      if (fac != NULL) {
         fac->lpVtbl->Release(fac);
      }
      if (ad != NULL) {
         ad->lpVtbl->Release(ad);
      }
      if (dxdev != NULL) {
         dxdev->lpVtbl->Release(dxdev);
      }
   }
   if (FAILED(hr) || sc == NULL || bb_rtv == NULL) {
      step_fail("flip-model swapchain / GetBuffer / RTV failed");
      goto out;
   }
   /* 交换链、后备缓冲与 RTV 都建成：清掉步骤名，否则只是屏上取点不对时 out: 会打出
    * 'CreateRenderTargetView failed, hr=0x00000000' 这样的假报错。后面的步骤失败时各自重设。 */
   what = "";

   ks = kit_ready(&k, dev, ctx);
   if (ks < 0) {
      what = "draw kit (CreateTexture2D / CreateShader)";
      hr = E_FAIL;
      step_fail("draw kit failed");
      goto out;
   }
   if (ks == 0) {
      skip = 1;
      goto out;
   }

   g_step = sname;
   /* 画面生成处：与 run_window 相同的慢速渐变，最后一帧的两种颜色是屏上取色判据。禁止写为频闪画面
    * （光敏性癫痫，P0 安全规则），见 docs/testing/display-safety.md */
   for (uint32_t f = 0; f < g_win_frames; f++) {
      float t = win_grad_t(f, g_win_frames);
      const float bg[4] = { t, 1.0f - t, 0.3f, 1.0f };
      D3D11_VIEWPORT vp;
      last_bg[0] = bg[0];
      last_bg[1] = bg[1];
      last_bg[2] = bg[2];
      last_tri[0] = 1.0f - t;
      last_tri[1] = t;
      last_tri[2] = 0.6f;
      vp.TopLeftX = 0.0f;
      vp.TopLeftY = 0.0f;
      vp.Width = (float)(g_win_w / 2);
      vp.Height = (float)(g_win_h / 2);
      vp.MinDepth = 0.0f;
      vp.MaxDepth = 1.0f;
      ctx->lpVtbl->ClearRenderTargetView(ctx, bb_rtv, bg);
      ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &bb_rtv, NULL);
      ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
      ctx->lpVtbl->RSSetState(ctx, k.rs);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->IASetInputLayout(ctx, NULL);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 0, NULL, NULL, NULL);
      ctx->lpVtbl->VSSetShader(ctx, k.vs_full, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, k.ps_color, NULL, 0);
      ctx->lpVtbl->PSSetConstantBuffers(ctx, 0, 1, &k.cb);
      cb_write(&k, last_tri[0], last_tri[1], last_tri[2], 1.0f, 0);
      ctx->lpVtbl->Draw(ctx, 3, 0);
      hr = win_present_timed(sc, &pt);
      printf("    flip frame %3u/%u Present hr=0x%08lx\n", f + 1, g_win_frames, (unsigned long)hr);
      win_pump();
      Sleep(16);
      if (FAILED(hr)) {
         what = "Present";
         step_fail("Present returned a failure HRESULT (early stop)");
         goto out;
      }
   }
   frames_ok = 1;
   step_ok();

   /* 判据：最后一帧合成之后的屏上两点。取色失败 / 不对 = FAIL；顺带打 GetDC(hwnd) 读回当参考 */
   {
      const int tri_x = (int)(g_win_w / 4), tri_y = (int)(g_win_h / 4);
      const int bg_x = (int)(g_win_w * 3 / 4), bg_y = (int)(g_win_h * 3 / 4);
      const int tr = (int)(last_tri[0] * 255.0f + 0.5f), tg = (int)(last_tri[1] * 255.0f + 0.5f),
                tb = (int)(last_tri[2] * 255.0f + 0.5f);
      const int br = (int)(last_bg[0] * 255.0f + 0.5f), bgc = (int)(last_bg[1] * 255.0f + 0.5f),
                bb_ = (int)(last_bg[2] * 255.0f + 0.5f);
      COLORREF c1, c2;
      HDC hdc;

      step_begin("flip window: screen pixels after DWM composition");
      dwm_settle();
      c1 = screen_px(hwnd, tri_x, tri_y);
      c2 = screen_px(hwnd, bg_x, bg_y);
      printf("(tri want ~%d,%d,%d bg want ~%d,%d,%d, tol 4) ", tr, tg, tb, br, bgc, bb_);
      if (c1 != CLR_INVALID && c2 != CLR_INVALID) {
         printf("screen px tri(%d,%d) = %u,%u,%u; bg(%d,%d) = %u,%u,%u", tri_x, tri_y, GetRValue(c1), GetGValue(c1),
                GetBValue(c1), bg_x, bg_y, GetRValue(c2), GetGValue(c2), GetBValue(c2));
      } else {
         printf("screen px readback: CLR_INVALID");
      }
      printf("; GetDpiForWindow=%u", win_dpi(hwnd)); /* 96 = 100%；0 = 取不到这个接口 */
      pass = rgb_near(c1, tr, tg, tb, 4) && rgb_near(c2, br, bgc, bb_, 4);
      if (pass) {
         step_ok();
      } else {
         step_fail("screen colors do not match the last frame (flip content not on screen?)");
      }
      hdc = GetDC(hwnd);
      if (hdc != NULL) {
         COLORREF r1 = GetPixel(hdc, tri_x, tri_y), r2 = GetPixel(hdc, bg_x, bg_y);
         printf("    GDI window-DC px tri = %u,%u,%u; bg = %u,%u,%u (reference only: flip model does not update the "
                "window's GDI bitmap)\n",
                GetRValue(r1), GetGValue(r1), GetBValue(r1), GetRValue(r2), GetGValue(r2), GetBValue(r2));
         ReleaseDC(hwnd, hdc);
      }

      /* 保持窗口供 Linkr 截图 */
      step_begin("hold flip window for screenshots");
      printf("(%u ms) ", g_win_hold_ms);
      fflush(stdout);
      for (uint32_t waited = 0; waited < g_win_hold_ms; waited += 50) {
         win_pump();
         Sleep(50);
      }
      step_ok();
   }

out:
   if (skip) {
      count_skip(item);
   } else {
      if (!pass && what[0] != '\0') {
         printf("    %s failed, hr=0x%08lx\n", what, (unsigned long)hr);
      }
      if (pt.n != 0) {
         win_present_report(item, &pt, hwnd); /* 交换链都没建成（没调用过 Present）时不打印 */
      }
      count(frames_ok && pass, item);
   }
   if (hwnd != NULL) {
      win_retire(hwnd);
   }
   if (bb_rtv != NULL) {
      bb_rtv->lpVtbl->Release(bb_rtv);
   }
   if (bb != NULL) {
      bb->lpVtbl->Release(bb);
   }
   if (sc != NULL) {
      sc->lpVtbl->Release(sc);
   }
   if (ks == 1) {
      kit_free(&k);
   }
   if (hwnd != NULL) {
      DestroyWindow(hwnd);
      win_pump();
   }
}

/* ---- -oneframe：仅交一帧的窗口模式 ---------------------------------------------------------------------------------
 * 用途：判 D3D11 的 BitBlt 模型帧仅交一帧时有没有在约 300 ms 内上屏。D3D9 走同一个 GPU 拷贝程序，板上仅交一帧时屏上
 * 落后一帧；-window 每项连着交 120 帧，后一帧会把前一帧带上屏，无法测出这种情况。
 * 窗口、画面与屏上取点同 d3d9probe -tri：客户区 256x256、置顶固定在 (64,64)、出现即是深灰（类背景刷 DKGRAY =
 * 404040）；交换链同 -window 的 BitBlt 项（B8G8R8A8、2 缓冲、DISCARD）。三组依次各一幅：深灰底上一个三角形，顶点在
 * 像素 (72,180)、(184,180)、(128,76) 的中心，颜色依次绿、蓝、黄。每组 Clear + Draw + 一次 Present(1,0)，这一组之后
 * 不再交帧。Present 后泵消息约 300 ms、DwmFlush 三次，从整屏 DC 取三角形中心 (128,145)（应是本组颜色）与客户区
 * 左上角内 (8,8)（应是深灰），容差 ±4。每幅保持约 1.1 秒再画下一幅：每秒至多换一幅，没有整窗换色（P0 安全规则，
 * 见 docs/testing/display-safety.md）。
 * 判据：one_window（窗口、交换链与画三角的件都建成）、one_draw1..3（Present 成功）、one_scr_in1..3、one_scr_bg1..3。
 * 着色器编译失败（没有 d3dcompiler_47.dll）时九项都 SKIP。 */

#define ONE_BG 64                /* 深灰底的三个通道，与类背景刷 DKGRAY_BRUSH 同值 */
#define ONE_IN_X 128
#define ONE_IN_Y 145
#define ONE_CORNER_X 8
#define ONE_CORNER_Y 8
#define ONE_SCREEN_MS 300u       /* Present 之后取点的时刻，同 d3d9probe -tri */
#define ONE_HOLD_MS 1100u        /* 每幅保持时长，防闪烁规则要求至少 1 秒 */
#define ONE_TOL 4

/* 保持期间正常泵消息，窗口才不会被标成未响应 */
static void
one_pump_for_ms(uint32_t ms)
{
   const ULONGLONG start = GetTickCount64();
   for (;;) {
      win_pump();
      if (GetTickCount64() - start >= ms) {
         return;
      }
      Sleep(10);
   }
}

/* DwmFlush 三次，不另睡（同 d3d9probe 的 dwm_settle；本文件的 dwm_settle 每次另睡 50 ms，取点时刻会晚约 150 ms） */
static void
one_dwm_flush(void)
{
   static HRESULT(WINAPI * flush)(void);
   static int tried;
   if (!tried) {
      HMODULE m = LoadLibraryA("dwmapi.dll");
      tried = 1;
      if (m) {
         flush = (HRESULT(WINAPI *)(void))(void *)(uintptr_t)GetProcAddress(m, "DwmFlush");
      }
   }
   for (int i = 0; i < 3; i++) {
      if (flush) {
         flush();
      } else {
         Sleep(16);
      }
   }
}

static void
run_oneframe(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   static const struct {
      const char *name;
      int r, g, b;
   } groups[3] = {
      { "green", 0, 255, 0 },
      { "blue", 0, 0, 255 },
      { "yellow", 255, 255, 0 },
   };
   /* 像素中心换算成 NDC（视口 256x256）：x = (像素中心 x - 128)/128，y = 1 - 像素中心 y/128，同 d3d9probe 的 g_tri_verts */
   static const float verts[3][2] = {
      { (72.5f - 128.0f) / 128.0f, 1.0f - 180.5f / 128.0f },
      { (184.5f - 128.0f) / 128.0f, 1.0f - 180.5f / 128.0f },
      { (128.5f - 128.0f) / 128.0f, 1.0f - 76.5f / 128.0f },
   };
   HWND hwnd = NULL;
   IDXGISwapChain *sc = NULL;
   ID3D11Texture2D *bb = NULL;
   ID3D11RenderTargetView *bb_rtv = NULL;
   ID3D11Buffer *vb = NULL;
   ID3D11InputLayout *layout = NULL;
   kit_t k;
   int ks = -1;
   HRESULT hr = S_OK;
   const char *what = "";

   memset(&k, 0, sizeof(k));

   win_dpi_aware(); /* 建窗口之前：屏上取点按物理像素，同 -window */
   step_begin("oneframe: window + swapchain");
   hwnd = win_open("d3d11probe -oneframe", WIN_SIZE, WIN_SIZE);
   if (hwnd == NULL) {
      what = "CreateWindowEx";
      hr = HRESULT_FROM_WIN32(GetLastError());
   } else {
      IDXGIDevice *dxdev = NULL;
      IDXGIAdapter *ad = NULL;
      IDXGIFactory *fac = NULL;
      what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
      hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
      if (SUCCEEDED(hr) && dxdev != NULL) {
         hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
      }
      if (SUCCEEDED(hr) && ad != NULL) {
         hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
      }
      if (SUCCEEDED(hr) && fac != NULL) {
         DXGI_SWAP_CHAIN_DESC sd;
         memset(&sd, 0, sizeof(sd));
         sd.BufferDesc.Width = WIN_SIZE;
         sd.BufferDesc.Height = WIN_SIZE;
         sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
         sd.SampleDesc.Count = 1;
         sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
         sd.BufferCount = 2;
         sd.OutputWindow = hwnd;
         sd.Windowed = TRUE;
         sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
         what = "CreateSwapChain (BitBlt model)";
         hr = fac->lpVtbl->CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc);
      }
      if (SUCCEEDED(hr) && sc != NULL) {
         what = "GetBuffer(0)";
         hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
      }
      if (SUCCEEDED(hr) && bb != NULL) {
         what = "CreateRenderTargetView";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &bb_rtv);
      }
      if (fac != NULL) {
         fac->lpVtbl->Release(fac);
      }
      if (ad != NULL) {
         ad->lpVtbl->Release(ad);
      }
      if (dxdev != NULL) {
         dxdev->lpVtbl->Release(dxdev);
      }
   }
   if (SUCCEEDED(hr) && bb_rtv != NULL) {
      step_ok();
      ks = kit_ready(&k, dev, ctx);
      if (ks < 0) {
         what = "draw kit (CreateTexture2D / CreateShader)";
         hr = E_FAIL;
         printf("\n");
      }
   } else {
      step_fail("CreateWindowEx / CreateSwapChain / GetBuffer / RTV failed");
   }
   if (ks == 1) {
      D3D11_BUFFER_DESC bd;
      D3D11_SUBRESOURCE_DATA init;
      D3D11_INPUT_ELEMENT_DESC ie;
      memset(&bd, 0, sizeof(bd));
      memset(&init, 0, sizeof(init));
      memset(&ie, 0, sizeof(ie));
      bd.Usage = D3D11_USAGE_IMMUTABLE;
      bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
      bd.ByteWidth = (UINT)sizeof(verts);
      init.pSysMem = verts;
      what = "CreateBuffer (immutable vertex buffer)";
      hr = dev->lpVtbl->CreateBuffer(dev, &bd, &init, &vb);
      if (SUCCEEDED(hr) && vb != NULL) {
         ie.SemanticName = "POSITION";
         ie.Format = DXGI_FORMAT_R32G32_FLOAT;
         ie.InputSlotClass = D3D11_INPUT_PER_VERTEX_DATA;
         what = "CreateInputLayout";
         hr = dev->lpVtbl->CreateInputLayout(dev, &ie, 1, k.vs_vb_code->lpVtbl->GetBufferPointer(k.vs_vb_code),
                                             k.vs_vb_code->lpVtbl->GetBufferSize(k.vs_vb_code), &layout);
      }
   }
   if (ks == 0) {
      printf("    oneframe: no shaders (see above)\n");
      count_skip("one_window");
      for (int g = 1; g <= 3; g++) {
         char nm[16];
         snprintf(nm, sizeof(nm), "one_draw%d", g);
         count_skip(nm);
         snprintf(nm, sizeof(nm), "one_scr_in%d", g);
         count_skip(nm);
         snprintf(nm, sizeof(nm), "one_scr_bg%d", g);
         count_skip(nm);
      }
      goto out;
   }
   if (FAILED(hr) || bb_rtv == NULL || vb == NULL || layout == NULL) {
      printf("    oneframe: %s failed, hr=0x%08lx\n", what, (unsigned long)hr);
      count(0, "one_window");
      for (int g = 1; g <= 3; g++) {
         char nm[16];
         snprintf(nm, sizeof(nm), "one_draw%d", g);
         count(0, nm);
         snprintf(nm, sizeof(nm), "one_scr_in%d", g);
         count(0, nm);
         snprintf(nm, sizeof(nm), "one_scr_bg%d", g);
         count(0, nm);
      }
      goto out;
   }
   count(1, "one_window");

   /* 画面生成处：深灰底上一个静止三角形，每组仅交一帧、保持约 1.1 秒。禁止写为频闪画面（光敏性癫痫，P0 安全规则），
    * 见 docs/testing/display-safety.md */
   for (int g = 0; g < 3; g++) {
      const float bg[4] = { ONE_BG / 255.0f, ONE_BG / 255.0f, ONE_BG / 255.0f, 1.0f };
      D3D11_VIEWPORT vp;
      UINT stride = 8, off = 0;
      char draw_nm[16], in_nm[16], bg_nm[16];
      POINT pin, pcorner;
      COLORREF ci, cb;

      snprintf(draw_nm, sizeof(draw_nm), "one_draw%d", g + 1);
      snprintf(in_nm, sizeof(in_nm), "one_scr_in%d", g + 1);
      snprintf(bg_nm, sizeof(bg_nm), "one_scr_bg%d", g + 1);

      g_step = "oneframe: draw + Present";
      vp.TopLeftX = 0.0f;
      vp.TopLeftY = 0.0f;
      vp.Width = (float)WIN_SIZE;
      vp.Height = (float)WIN_SIZE;
      vp.MinDepth = 0.0f;
      vp.MaxDepth = 1.0f;
      ctx->lpVtbl->ClearRenderTargetView(ctx, bb_rtv, bg);
      ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &bb_rtv, NULL);
      ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
      ctx->lpVtbl->RSSetState(ctx, k.rs);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->IASetInputLayout(ctx, layout);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
      ctx->lpVtbl->VSSetShader(ctx, k.vs_vb, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, k.ps_color, NULL, 0);
      ctx->lpVtbl->PSSetConstantBuffers(ctx, 0, 1, &k.cb);
      cb_write(&k, groups[g].r / 255.0f, groups[g].g / 255.0f, groups[g].b / 255.0f, 1.0f, 0);
      ctx->lpVtbl->Draw(ctx, 3, 0);
      hr = sc->lpVtbl->Present(sc, 1, 0);
      printf("    one[%d] %s: Clear/Draw/Present(1,0) hr=0x%08lx\n", g, groups[g].name, (unsigned long)hr);
      count(SUCCEEDED(hr), draw_nm);

      /* 仅交了这一帧：等约 300 ms、DwmFlush 之后取屏上两点，取完接着保持剩下的时长，画面不变 */
      g_step = "oneframe: hold";
      one_pump_for_ms(ONE_SCREEN_MS);
      g_step = "oneframe: screen pixels";
      one_dwm_flush();
      pin.x = ONE_IN_X;
      pin.y = ONE_IN_Y;
      pcorner.x = ONE_CORNER_X;
      pcorner.y = ONE_CORNER_Y;
      ci = screen_px(hwnd, ONE_IN_X, ONE_IN_Y);
      cb = screen_px(hwnd, ONE_CORNER_X, ONE_CORNER_Y);
      ClientToScreen(hwnd, &pin);
      ClientToScreen(hwnd, &pcorner);
      if (ci != CLR_INVALID && cb != CLR_INVALID) {
         printf("    one_screen[%d]: %u ms after Present, screen px in=(%d,%d)@(%ld,%ld) = %u,%u,%u want ~%d,%d,%d; "
                "corner=(%d,%d)@(%ld,%ld) = %u,%u,%u want ~%d,%d,%d (tol %d); GetDpiForWindow=%u\n",
                g, ONE_SCREEN_MS, ONE_IN_X, ONE_IN_Y, (long)pin.x, (long)pin.y, GetRValue(ci), GetGValue(ci),
                GetBValue(ci), groups[g].r, groups[g].g, groups[g].b, ONE_CORNER_X, ONE_CORNER_Y, (long)pcorner.x,
                (long)pcorner.y, GetRValue(cb), GetGValue(cb), GetBValue(cb), ONE_BG, ONE_BG, ONE_BG, ONE_TOL,
                win_dpi(hwnd));
      } else {
         printf("    one_screen[%d]: screen px readback: CLR_INVALID (in %s, corner %s); GetDpiForWindow=%u\n", g,
                ci == CLR_INVALID ? "invalid" : "ok", cb == CLR_INVALID ? "invalid" : "ok", win_dpi(hwnd));
      }
      count(rgb_near(ci, groups[g].r, groups[g].g, groups[g].b, ONE_TOL), in_nm);
      count(rgb_near(cb, ONE_BG, ONE_BG, ONE_BG, ONE_TOL), bg_nm);

      g_step = "oneframe: hold";
      one_pump_for_ms(ONE_HOLD_MS - ONE_SCREEN_MS);
   }

out:
   if (hwnd != NULL) {
      win_retire(hwnd);
   }
   if (layout != NULL) {
      layout->lpVtbl->Release(layout);
   }
   if (vb != NULL) {
      vb->lpVtbl->Release(vb);
   }
   if (bb_rtv != NULL) {
      bb_rtv->lpVtbl->Release(bb_rtv);
   }
   if (bb != NULL) {
      bb->lpVtbl->Release(bb);
   }
   if (sc != NULL) {
      sc->lpVtbl->Release(sc);
   }
   if (ks == 1) {
      kit_free(&k);
   }
   if (hwnd != NULL) {
      DestroyWindow(hwnd);
      win_pump();
   }
}

/* ---- -dcomp：三类交换链的屏上逐像素判据 -----------------------------------------------------------------------------
 * 开发板上 Edge 缺省配置（DirectComposition 合成交换链）的帧在驱动里被跳过、整窗空白。本模式在
 * 选中适配器上另建一台 BGRA_SUPPORT 设备（Chromium 的写法），三类交换链各一项，都开同样的 256x256 置顶窗口：
 *   dcomp_composition  IDXGIFactory2::CreateSwapChainForComposition（FLIP_SEQUENTIAL、2 缓冲、STRETCH、ALPHA IGNORE）+
 *                      DCompositionCreateDevice → CreateTargetForHwnd(topmost) → CreateVisual → SetContent(交换链) →
 *                      SetRoot → Commit；
 *   dcomp_hwnd_flip    窗口交换链 FLIP_SEQUENTIAL（2 缓冲）；
 *   dcomp_hwnd_blt     窗口交换链 DISCARD（BitBlt 模型，2 缓冲）。
 * 每帧只用 Clear + CopySubresourceRegion（不要着色器 / d3dcompiler）：整张后备缓冲清成底色，左上 128x128 拷进一块清成
 * 块色的纹理，Present(1,0)。最后一帧底色 = (255, 0, B)（B 每项不同：64 / 115 / 166，前一项的残影过不了下一项），
 * 块色 = (0, 255, 153)。最后一帧交出、DwmFlush 之后把窗口客户区从整屏 DC BitBlt 到 32bpp DIB，256x256 逐像素比
 * （±4），全对才 PASS；鼠标指针所在的 128x128 方框不比（打出跳过的像素数）。进程先设 per-monitor DPI 感知，免得
 * 缩放的显示器把窗口内容拉伸；每个窗口请 DWM 不切圆角（Windows 11）。要会话 1（交互桌面）才截得到屏。 */

#define DC_QUAD (WIN_SIZE / 2u)
#define DC_TOL 4

/* dcomp.h 只给 C++（成员重载 + 引用参数）。这里按 vtable 槽位声明用得到的四个接口的 C 视图
 * [SDK: um/dcomp.h 的 IDCompositionDevice、IDCompositionTarget、IDCompositionVisual]：
 *   IDCompositionDevice  3 Commit、4 WaitForCommitCompletion、5 GetFrameStatistics、6 CreateTargetForHwnd、7 CreateVisual、
 *                        8 CreateSurface、9 CreateVirtualSurface、10 CreateSurfaceFromHandle；
 *   IDCompositionTarget  3 SetRoot；
 *   IDCompositionVisual  3～6 SetOffsetX ×2、SetOffsetY ×2，7 SetTransform（变换对象）、8 SetTransform（矩阵）、
 *                        9 SetTransformParent、10 SetEffect、11 SetBitmapInterpolationMode、12 SetBorderMode、
 *                        13～14 SetClip ×2，15 = SetContent（MSVC 把同名重载排在一起、组内倒序，所以
 *                        dcomp.h 里先声明的矩阵一支在槽 8、后声明的变换对象一支在槽 7）。 */
typedef struct pdc_target pdc_target;
typedef struct pdc_visual pdc_visual;
typedef struct pdc_device pdc_device;
/* IDCompositionVisual::SetTransform 的矩阵参数是 D2D_MATRIX_3X2_F（m11 m12 m21 m22 dx dy，按引用传）
 * [SDK: um/dcommon.h 的 D2D_MATRIX_3X2_F]。这里仅用到缩放，按同一布局声明一个结构，不引 d2d1.h。 */
typedef struct pdc_matrix_3x2 {
   float m11, m12;
   float m21, m22;
   float dx, dy;
} pdc_matrix_3x2;
typedef struct pdc_device_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(pdc_device *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(pdc_device *self);
   ULONG(STDMETHODCALLTYPE *Release)(pdc_device *self);
   HRESULT(STDMETHODCALLTYPE *Commit)(pdc_device *self);
   HRESULT(STDMETHODCALLTYPE *WaitForCommitCompletion)(pdc_device *self);
   void *GetFrameStatistics;
   HRESULT(STDMETHODCALLTYPE *CreateTargetForHwnd)(pdc_device *self, HWND hwnd, BOOL topmost, pdc_target **target);
   HRESULT(STDMETHODCALLTYPE *CreateVisual)(pdc_device *self, pdc_visual **visual);
   void *CreateSurface;
   void *CreateVirtualSurface;
   HRESULT(STDMETHODCALLTYPE *CreateSurfaceFromHandle)(pdc_device *self, HANDLE handle, IUnknown **surface);
} pdc_device_vtbl;
struct pdc_device {
   const pdc_device_vtbl *lpVtbl;
};
typedef struct pdc_target_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(pdc_target *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(pdc_target *self);
   ULONG(STDMETHODCALLTYPE *Release)(pdc_target *self);
   HRESULT(STDMETHODCALLTYPE *SetRoot)(pdc_target *self, pdc_visual *visual);
} pdc_target_vtbl;
struct pdc_target {
   const pdc_target_vtbl *lpVtbl;
};
typedef struct pdc_visual_vtbl {
   HRESULT(STDMETHODCALLTYPE *QueryInterface)(pdc_visual *self, REFIID riid, void **out);
   ULONG(STDMETHODCALLTYPE *AddRef)(pdc_visual *self);
   ULONG(STDMETHODCALLTYPE *Release)(pdc_visual *self);
   void *slots_3_6[4];
   void *SetTransformObject;
   HRESULT(STDMETHODCALLTYPE *SetTransform)(pdc_visual *self, const pdc_matrix_3x2 *matrix);
   void *slots_9_14[6];
   HRESULT(STDMETHODCALLTYPE *SetContent)(pdc_visual *self, IUnknown *content);
} pdc_visual_vtbl;
struct pdc_visual {
   const pdc_visual_vtbl *lpVtbl;
};
typedef HRESULT(WINAPI *PFN_PDC_CREATEDEVICE)(IDXGIDevice *dxgi, REFIID iid, void **out);
typedef HRESULT(WINAPI *PFN_PDC_CREATESURFACEHANDLE)(DWORD desired_access, SECURITY_ATTRIBUTES *attributes,
                                                     HANDLE *surface_handle);
/* IID_IDCompositionDevice [SDK: um/dcomp.h] */
DEFINE_GUID(PDC_IID_IDCompositionDevice, 0xc37ea93a, 0xe7aa, 0x450d, 0xb1, 0x6f, 0x97, 0x46, 0xcb, 0x04, 0x07, 0xf3);

enum { DC_KIND_COMP, DC_KIND_FLIP, DC_KIND_BLT };
static const struct {
   const char *item;
   const char *desc;
   float bg_b; /* 最后一帧底色的蓝分量（每项不同） */
} dc_kinds[3] = {
   { "dcomp_composition", "CreateSwapChainForComposition (FLIP_SEQUENTIAL) + DirectComposition visual", 0.25f },
   { "dcomp_hwnd_flip", "CreateSwapChain hwnd FLIP_SEQUENTIAL", 0.45f },
   { "dcomp_hwnd_blt", "CreateSwapChain hwnd DISCARD (BitBlt model)", 0.65f },
};
static uint32_t g_dc_frames = 30;      /* -dcomp [frames] [holdsec] */
static uint32_t g_dc_hold_ms = 2000;

static int
dc_unorm(float f)
{
   return (int)(f * 255.0f + 0.5f);
}

/* 屏上 (x0,y0) 起 w×h 的像素：整屏 DC → 32bpp 自上而下 DIB 段（BitBlt，不带 CAPTUREBLT）。返回 BGRX 像素
 * （调用方 free），失败 NULL 并在 *gle 回 GetLastError */
static uint8_t *
dc_screen_grab(int x0, int y0, int w, int h, DWORD *gle)
{
   HDC sdc = GetDC(NULL);
   HDC mdc = NULL;
   HBITMAP bm = NULL, old = NULL;
   void *bits = NULL;
   uint8_t *out = NULL;
   BITMAPINFO bi;

   *gle = 0;
   if (sdc == NULL) {
      *gle = GetLastError();
      return NULL;
   }
   memset(&bi, 0, sizeof(bi));
   bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
   bi.bmiHeader.biWidth = w;
   bi.bmiHeader.biHeight = -h; /* 负高 = 自上而下 */
   bi.bmiHeader.biPlanes = 1;
   bi.bmiHeader.biBitCount = 32;
   bi.bmiHeader.biCompression = BI_RGB;
   mdc = CreateCompatibleDC(sdc);
   bm = mdc ? CreateDIBSection(sdc, &bi, DIB_RGB_COLORS, &bits, NULL, 0) : NULL;
   if (bm != NULL && bits != NULL) {
      old = (HBITMAP)SelectObject(mdc, bm);
      if (BitBlt(mdc, 0, 0, w, h, sdc, x0, y0, SRCCOPY)) {
         GdiFlush();
         out = (uint8_t *)malloc((size_t)w * (size_t)h * 4u);
         if (out != NULL) {
            memcpy(out, bits, (size_t)w * (size_t)h * 4u);
         }
      } else {
         *gle = GetLastError();
      }
      SelectObject(mdc, old);
   } else {
      *gle = GetLastError();
   }
   if (bm != NULL) {
      DeleteObject(bm);
   }
   if (mdc != NULL) {
      DeleteDC(mdc);
   }
   ReleaseDC(NULL, sdc);
   return out;
}

/* Windows 11 的 DWM 给顶层窗口切圆角，客户区下面两个角各有十几个像素是桌面（PC 首运行 36 个不对，全在 (0,249) 起的角上）。
 * 逐像素比之前请 DWM 别切：DwmSetWindowAttribute(DWMWA_WINDOW_CORNER_PREFERENCE = 33, DWMWCP_DONOTROUND = 1)
 * [SDK: um/dwmapi.h]；dwmapi 动态取（同 dwm_settle）。回 hr，老系统上失败不影响别的 */
static HRESULT
dc_no_round_corners(HWND hwnd)
{
   typedef HRESULT(WINAPI * PFN_DWMSETATTR)(HWND h, DWORD attr, LPCVOID val, DWORD size);
   HMODULE m = LoadLibraryA("dwmapi.dll");
   PFN_DWMSETATTR f = m ? (PFN_DWMSETATTR)(void *)(uintptr_t)GetProcAddress(m, "DwmSetWindowAttribute") : NULL;
   const DWORD pref = 1; /* DWMWCP_DONOTROUND */
   return f ? f(hwnd, 33u /* DWMWA_WINDOW_CORNER_PREFERENCE */, &pref, (DWORD)sizeof(pref))
            : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
}

/* 一项。dev / ctx = BGRA 设备。判据：每帧 Present 成功 + 屏上 256x256 逐像素对 */
static void
run_dcomp_item(ID3D11Device *dev, ID3D11DeviceContext *ctx, int kind)
{
   const char *item = dc_kinds[kind].item;
   HWND hwnd = NULL;
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   IDXGIFactory2 *fac2 = NULL;
   IDXGISwapChain *sc = NULL;
   IDXGISwapChain1 *sc1 = NULL;
   pdc_device *dcd = NULL;
   pdc_target *dct = NULL;
   pdc_visual *dcv = NULL;
   ID3D11Texture2D *bb = NULL, *quad = NULL;
   ID3D11RenderTargetView *bb_rtv = NULL, *quad_rtv = NULL;
   uint8_t *px = NULL;
   HRESULT hr = S_OK;
   const char *what = "";
   int frames_ok = 0, pass = 0;
   char sname[96];
   float last_bg[3] = { 0.0f, 0.0f, 0.0f }, last_q[3] = { 0.0f, 0.0f, 0.0f };

   snprintf(sname, sizeof(sname), "dcomp: %s", item);
   step_begin(sname);
   printf("(%s) ", dc_kinds[kind].desc);
   hwnd = win_open(item, WIN_SIZE, WIN_SIZE);
   if (hwnd == NULL) {
      what = "CreateWindowEx";
      hr = HRESULT_FROM_WIN32(GetLastError());
      step_fail("CreateWindowEx failed");
      goto out;
   }
   hr = dc_no_round_corners(hwnd);
   printf("(square corners hr=0x%08lx) ", (unsigned long)hr);
   what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (FAILED(hr) || fac == NULL) {
      step_fail("device -> adapter -> factory failed");
      goto out;
   }
   if (kind == DC_KIND_COMP) {
      DXGI_SWAP_CHAIN_DESC1 d1;
      HMODULE dm;
      PFN_PDC_CREATEDEVICE create;
      what = "QueryInterface(IDXGIFactory2)";
      hr = fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory2, (void **)&fac2);
      if (SUCCEEDED(hr) && fac2 != NULL) {
         memset(&d1, 0, sizeof(d1));
         d1.Width = WIN_SIZE;
         d1.Height = WIN_SIZE;
         d1.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
         d1.SampleDesc.Count = 1;
         d1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
         d1.BufferCount = 2;
         d1.Scaling = DXGI_SCALING_STRETCH; /* 合成交换链只收 STRETCH */
         d1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
         d1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
         what = "CreateSwapChainForComposition";
         hr = fac2->lpVtbl->CreateSwapChainForComposition(fac2, (IUnknown *)dev, &d1, NULL, &sc1);
         sc = (IDXGISwapChain *)sc1; /* IDXGISwapChain1 的 vtable 以 IDXGISwapChain 开头 */
      }
      if (SUCCEEDED(hr) && sc1 != NULL) {
         /* dcomp.dll 动态取（build-tests 的导入表白名单里没有它） */
         what = "LoadLibrary(dcomp.dll) / DCompositionCreateDevice";
         dm = LoadLibraryA("dcomp.dll");
         create = dm ? (PFN_PDC_CREATEDEVICE)(void *)(uintptr_t)GetProcAddress(dm, "DCompositionCreateDevice") : NULL;
         hr = create ? create(dxdev, &PDC_IID_IDCompositionDevice, (void **)&dcd) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
      }
      if (SUCCEEDED(hr) && dcd != NULL) {
         what = "IDCompositionDevice::CreateTargetForHwnd";
         hr = dcd->lpVtbl->CreateTargetForHwnd(dcd, hwnd, TRUE, &dct);
      }
      if (SUCCEEDED(hr) && dct != NULL) {
         what = "IDCompositionDevice::CreateVisual";
         hr = dcd->lpVtbl->CreateVisual(dcd, &dcv);
      }
      if (SUCCEEDED(hr) && dcv != NULL) {
         what = "IDCompositionVisual::SetContent(swapchain)";
         hr = dcv->lpVtbl->SetContent(dcv, (IUnknown *)sc1);
      }
      if (SUCCEEDED(hr) && dcv != NULL) {
         what = "IDCompositionTarget::SetRoot";
         hr = dct->lpVtbl->SetRoot(dct, dcv);
      }
      if (SUCCEEDED(hr) && dcv != NULL) {
         what = "IDCompositionDevice::Commit";
         hr = dcd->lpVtbl->Commit(dcd);
      }
      if (FAILED(hr) || dcv == NULL) {
         step_fail("composition swapchain / DirectComposition setup failed");
         goto out;
      }
   } else {
      DXGI_SWAP_CHAIN_DESC sd;
      memset(&sd, 0, sizeof(sd));
      sd.BufferDesc.Width = WIN_SIZE;
      sd.BufferDesc.Height = WIN_SIZE;
      sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      sd.SampleDesc.Count = 1;
      sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      sd.BufferCount = 2;
      sd.OutputWindow = hwnd;
      sd.Windowed = TRUE;
      sd.SwapEffect = kind == DC_KIND_FLIP ? DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL : DXGI_SWAP_EFFECT_DISCARD;
      what = "CreateSwapChain (hwnd)";
      hr = fac->lpVtbl->CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc);
      if (FAILED(hr) || sc == NULL) {
         step_fail("hwnd swapchain failed");
         goto out;
      }
   }
   what = "GetBuffer(0) / RTV / 128x128 block texture";
   hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
   if (SUCCEEDED(hr) && bb != NULL) {
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &bb_rtv);
   }
   if (SUCCEEDED(hr)) {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = DC_QUAD;
      td.Height = DC_QUAD;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &quad);
   }
   if (SUCCEEDED(hr) && quad != NULL) {
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)quad, NULL, &quad_rtv);
   }
   if (FAILED(hr) || bb_rtv == NULL || quad_rtv == NULL) {
      step_fail("back buffer / block texture setup failed");
      goto out;
   }

   g_step = sname;
   /* 画面生成处：底色与左上色块做慢速渐变，最后一帧逐像素核对；三项底色的蓝分量不同，前一项的残影过不了下一项。
    * 禁止写为频闪画面（光敏性癫痫，P0 安全规则），见 docs/testing/display-safety.md */
   for (uint32_t f = 0; f < g_dc_frames; f++) {
      const float t = win_grad_t(f, g_dc_frames);
      const float bg[4] = { t, 1.0f - t, dc_kinds[kind].bg_b, 1.0f };
      const float q[4] = { 1.0f - t, t, 0.6f, 1.0f };
      memcpy(last_bg, bg, sizeof(last_bg));
      memcpy(last_q, q, sizeof(last_q));
      ctx->lpVtbl->ClearRenderTargetView(ctx, quad_rtv, q);
      ctx->lpVtbl->ClearRenderTargetView(ctx, bb_rtv, bg);
      ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)bb, 0, 0, 0, 0, (ID3D11Resource *)quad, 0, NULL);
      hr = sc->lpVtbl->Present(sc, 1, 0);
      if (f < 3 || f + 1 == g_dc_frames || FAILED(hr)) {
         printf("\n    %s frame %3u/%u Present hr=0x%08lx", item, f + 1, g_dc_frames, (unsigned long)hr);
      }
      win_pump();
      Sleep(16);
      if (FAILED(hr)) {
         what = "Present";
         printf("\n");
         step_fail("Present returned a failure HRESULT (early stop)");
         goto out;
      }
   }
   printf("\n");
   frames_ok = 1;
   step_ok();

   {
      const int qr = dc_unorm(last_q[0]), qg = dc_unorm(last_q[1]), qb = dc_unorm(last_q[2]);
      const int br = dc_unorm(last_bg[0]), bgc = dc_unorm(last_bg[1]), bbl = dc_unorm(last_bg[2]);
      POINT org;
      CURSORINFO ci;
      DWORD gle = 0;
      int bad = 0, masked = 0, fx = -1, fy = -1, fr = 0, fg = 0, fb = 0, fwr = 0, fwg = 0, fwb = 0;
      int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;
      const int n = (int)WIN_SIZE;

      step_begin("dcomp: screen grab after DWM composition");
      dwm_settle();
      org.x = 0;
      org.y = 0;
      ClientToScreen(hwnd, &org);
      memset(&ci, 0, sizeof(ci));
      ci.cbSize = sizeof(ci);
      if (GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING)) {
         cx0 = ci.ptScreenPos.x - 64;
         cy0 = ci.ptScreenPos.y - 64;
         cx1 = ci.ptScreenPos.x + 64;
         cy1 = ci.ptScreenPos.y + 64;
      }
      px = dc_screen_grab(org.x, org.y, n, n, &gle);
      printf("(client at screen %ld,%ld, %dx%d; block want ~%d,%d,%d bg want ~%d,%d,%d, tol %d) ", (long)org.x,
             (long)org.y, n, n, qr, qg, qb, br, bgc, bbl, DC_TOL);
      if (px == NULL) {
         what = "screen grab (GetDC(NULL) / CreateDIBSection / BitBlt)";
         hr = HRESULT_FROM_WIN32(gle);
         step_fail("screen grab failed (needs the interactive desktop, session 1)");
         goto out;
      }
      for (int y = 0; y < n; y++) {
         for (int x = 0; x < n; x++) {
            const uint8_t *p = px + ((size_t)y * (size_t)n + (size_t)x) * 4u;
            const int inq = x < (int)DC_QUAD && y < (int)DC_QUAD;
            const int wr = inq ? qr : br, wg = inq ? qg : bgc, wb = inq ? qb : bbl;
            const int sx = org.x + x, sy = org.y + y;
            if (sx >= cx0 && sx < cx1 && sy >= cy0 && sy < cy1) {
               masked++;
               continue;
            }
            if (abs((int)p[2] - wr) > DC_TOL || abs((int)p[1] - wg) > DC_TOL || abs((int)p[0] - wb) > DC_TOL) {
               if (bad == 0) {
                  fx = x;
                  fy = y;
                  fr = p[2];
                  fg = p[1];
                  fb = p[0];
                  fwr = wr;
                  fwg = wg;
                  fwb = wb;
               }
               bad++;
            }
         }
      }
      {
         const uint8_t *c1 = px + ((size_t)(n / 4) * (size_t)n + (size_t)(n / 4)) * 4u;
         const uint8_t *c2 = px + ((size_t)(n * 3 / 4) * (size_t)n + (size_t)(n * 3 / 4)) * 4u;
         printf("block(64,64) = %u,%u,%u; bg(192,192) = %u,%u,%u; mismatches %d of %d (cursor box skipped %d)", c1[2], c1[1],
                c1[0], c2[2], c2[1], c2[0], bad, n * n - masked, masked);
      }
      pass = bad == 0 && masked < n * n;
      if (pass) {
         step_ok();
      } else {
         step_fail("screen pixels do not match the last frame (frame not composed by DWM?)");
         if (bad) {
            printf("    DCOMP %s first bad pixel (%d,%d) got %d,%d,%d want %d,%d,%d\n", item, fx, fy, fr, fg, fb, fwr, fwg, fwb);
         }
         what = "";
      }

      step_begin("dcomp: hold window for screenshots");
      printf("(%u ms) ", g_dc_hold_ms);
      fflush(stdout);
      for (uint32_t waited = 0; waited < g_dc_hold_ms; waited += 50) {
         win_pump();
         Sleep(50);
      }
      step_ok();
   }

out:
   if (!pass && what[0] != '\0') {
      printf("    %s: %s failed, hr=0x%08lx\n", item, what, (unsigned long)hr);
   }
   count(frames_ok && pass, item);
   free(px);
   if (hwnd != NULL) {
      win_retire(hwnd);
   }
   if (quad_rtv != NULL) {
      quad_rtv->lpVtbl->Release(quad_rtv);
   }
   if (quad != NULL) {
      quad->lpVtbl->Release(quad);
   }
   if (bb_rtv != NULL) {
      bb_rtv->lpVtbl->Release(bb_rtv);
   }
   if (bb != NULL) {
      bb->lpVtbl->Release(bb);
   }
   if (dcv != NULL) {
      dcv->lpVtbl->Release(dcv);
   }
   if (dct != NULL) {
      dct->lpVtbl->Release(dct);
   }
   if (dcd != NULL) {
      dcd->lpVtbl->Release(dcd);
   }
   if (sc != NULL) {
      sc->lpVtbl->Release(sc); /* 合成项里 sc == sc1，只放一次 */
   }
   if (fac2 != NULL) {
      fac2->lpVtbl->Release(fac2);
   }
   if (fac != NULL) {
      fac->lpVtbl->Release(fac);
   }
   if (ad != NULL) {
      ad->lpVtbl->Release(ad);
   }
   if (dxdev != NULL) {
      dxdev->lpVtbl->Release(dxdev);
   }
   ctx->lpVtbl->ClearState(ctx);
   ctx->lpVtbl->Flush(ctx);
   if (hwnd != NULL) {
      DestroyWindow(hwnd);
      win_pump();
   }
}

/* 进程 per-monitor DPI 感知：先试 Win10 1703+ 的 SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2)，
 * 取不到时退回 SetProcessDPIAware。返回 2 = per-monitor V2，1 = system，0 = 都没设成；*gle 留
 * per-monitor 调用失败的错误码（dc_dpi_aware 的日志口径不变）。 */
static int
dpi_aware_per_monitor(DWORD *gle)
{
   typedef BOOL(WINAPI * PFN_SETDPICTX)(HANDLE ctx);
   typedef BOOL(WINAPI * PFN_SETDPIAWARE)(void);
   HMODULE u = GetModuleHandleA("user32.dll");
   PFN_SETDPICTX f = u ? (PFN_SETDPICTX)(void *)(uintptr_t)GetProcAddress(u, "SetProcessDpiAwarenessContext") : NULL;
   /* (HANDLE)-4 = DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 [SDK: shared/windef.h] */
   const BOOL v2 = f ? f((HANDLE)(intptr_t)-4) : FALSE;
   if (gle != NULL) {
      *gle = v2 ? ERROR_SUCCESS : GetLastError();
   }
   if (v2) {
      return 2;
   }
   PFN_SETDPIAWARE g = u ? (PFN_SETDPIAWARE)(void *)(uintptr_t)GetProcAddress(u, "SetProcessDPIAware") : NULL;
   if (g != NULL && g()) {
      return 1;
   }
   return 0;
}

/* -dcomp：先设 per-monitor DPI 感知（建窗口之前；user32 动态取，Win10 1703+），缩放的显示器上窗口内容不被拉伸、
 * 客户区坐标与屏上像素一一对应 */
static void
dc_dpi_aware(void)
{
   DWORD gle = 0;
   const int lvl = dpi_aware_per_monitor(&gle);
   printf("    -dcomp: SetProcessDpiAwarenessContext(PER_MONITOR_AWARE_V2) %s (gle=%lu)\n",
          lvl == 2 ? "ok" : "not set", lvl == 2 ? 0ul : (unsigned long)gle);
}

/* -dcomp：BGRA 设备 + 三项（设备建不成三项都记 FAIL） */
static void
run_dcomp(IDXGIAdapter1 *ad)
{
   static const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                            D3D_FEATURE_LEVEL_10_0 };
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   D3D_FEATURE_LEVEL got = (D3D_FEATURE_LEVEL)0;
   HRESULT hr;

   step_begin("dcomp: BGRA device");
   hr = probe_create_device(ad, D3D11_CREATE_DEVICE_BGRA_SUPPORT, g_fl10 ? &fls[3] : fls, g_fl10 ? 1u : 4u, &dev, &got,
                            &ctx);
   printf("D3D11CreateDevice(BGRA_SUPPORT) hr=0x%08lx fl=%s", (unsigned long)hr, SUCCEEDED(hr) ? fl_name(got) : "none");
   if (FAILED(hr) || dev == NULL || ctx == NULL) {
      step_fail("BGRA device failed");
      for (int k = 0; k < 3; k++) {
         count(0, dc_kinds[k].item);
      }
      return;
   }
   step_ok();
   for (int k = 0; k < 3; k++) {
      run_dcomp_item(dev, ctx, k);
   }
   ctx->lpVtbl->Release(ctx);
   dev->lpVtbl->Release(dev);
}

/* -donotwait：GPU 上有长时间运行的作业时 Map(READ, DO_NOT_WAIT) 不阻塞、能轮询到、读对；不带标志的
 * Map 等到并读对。流程：1024x1024 B8G8R8A8 RT（画 DNW_DRAWS 个全屏三角，PS 带 DNW_LOOP 次循环，最后一个
 * 的颜色是已知色；着色器编译失败时退回 ClearRenderTargetView 多次）→ Flush → CopyResource 到 staging →
 *   第 1 遍：Map(READ, DO_NOT_WAIT)。首次返回必须是 S_OK 或 DXGI_ERROR_WAS_STILL_DRAWING，且调用本身 < 250 ms
 *     （没阻塞）；是 WAS_STILL_DRAWING 就每 1 ms 再试到成功（上限 20 s）；成功后逐像素核已知色。
 *   第 2 遍：换色再画一遍，Map(READ, 0)（会等）必须成功并逐像素读对。
 * 判据项 donotwait。首次返回里"忙"（WAS_STILL_DRAWING）出现与否仅打印，不进判据：D3D 用户态驱动把
 * staging 拷贝做成同步时（开发板上 panfrost 的 CopyResource 是 CPU 拷贝，等 GPU 发生在拷贝里，与本文件
 * -hang 注释同），Map 时 GPU 已经空闲；WARP 与独立显卡的拷贝是异步的，应能看到"忙"。 */
#define DNW_SIZE 1024u
#define DNW_DRAWS 24u
#define DNW_LOOP 400u

static void
run_donotwait(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   kit_t k;
   int ks;
   ID3D11Texture2D *rt = NULL, *stg = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   int ok = 1;
   int busy_seen = 0;
   /* 两遍的已知色（R,G,B 字节）；中间的画用别的色，读回要是旧帧 / 半帧就对不上 */
   static const unsigned char final_rgb[2][3] = { { 0x33, 0x99, 0x66 }, { 0xB3, 0x19, 0xE6 } };
   double t_work[2] = { 0, 0 }, t_copy[2] = { 0, 0 }, t_first = 0, t_ready = 0, t_block = 0;
   HRESULT first_hr = S_OK, block_hr = S_OK;
   unsigned polls = 0;

   ks = kit_ready(&k, dev, ctx);
   if (ks < 0) {
      count(0, "donotwait");
      return;
   }
   if (ks == 0) {
      printf("    shaders unavailable: GPU work falls back to repeated ClearRenderTargetView\n");
   }

   step_begin("donotwait: rt + staging 1024x1024");
   {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = DNW_SIZE;
      td.Height = DNW_SIZE;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      ok = SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &rt)) && rt != NULL;
      if (ok) {
         ok = SUCCEEDED(dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)rt, NULL, &rtv)) && rtv != NULL;
      }
      if (ok) {
         td.Usage = D3D11_USAGE_STAGING;
         td.BindFlags = 0;
         td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
         ok = SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &stg)) && stg != NULL;
      }
      if (ok) {
         step_ok();
      } else {
         step_fail("CreateTexture2D / CreateRenderTargetView failed");
      }
   }

   for (int pass = 0; ok && pass < 2; pass++) {
      const float fr = final_rgb[pass][0] / 255.0f, fg = final_rgb[pass][1] / 255.0f, fb = final_rgb[pass][2] / 255.0f;
      const unsigned char want[4] = { final_rgb[pass][2], final_rgb[pass][1], final_rgb[pass][0], 0xFF }; /* B,G,R,A */
      D3D11_MAPPED_SUBRESOURCE m;
      HRESULT mr;
      double t0, tp;
      char sname[64];

      snprintf(sname, sizeof(sname), "donotwait pass %d: GPU work + Flush", pass + 1);
      step_begin(sname);
      t0 = now_ms();
      if (ks == 1) {
         D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)DNW_SIZE, (float)DNW_SIZE, 0.0f, 1.0f };
         ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &rtv, NULL);
         ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
         ctx->lpVtbl->RSSetState(ctx, k.rs);
         ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
         ctx->lpVtbl->IASetInputLayout(ctx, NULL);
         ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 0, NULL, NULL, NULL);
         ctx->lpVtbl->VSSetShader(ctx, k.vs_full, NULL, 0);
         ctx->lpVtbl->PSSetShader(ctx, k.ps_hang, NULL, 0); /* 循环 misc.x 次再输出 color（循环对颜色的影响 ~1e-30） */
         ctx->lpVtbl->PSSetConstantBuffers(ctx, 0, 1, &k.cb);
         for (unsigned i = 0; i < DNW_DRAWS; i++) {
            const int last = i + 1 == DNW_DRAWS;
            if (!cb_write(&k, last ? fr : 1.0f - fr, last ? fg : 0.5f, last ? fb : 1.0f - fb, 1.0f, DNW_LOOP)) {
               ok = 0;
               break;
            }
            ctx->lpVtbl->Draw(ctx, 3, 0);
         }
      } else {
         for (unsigned i = 0; i < DNW_DRAWS; i++) {
            const int last = i + 1 == DNW_DRAWS;
            const float c[4] = { last ? fr : 1.0f - fr, last ? fg : 0.5f, last ? fb : 1.0f - fb, 1.0f };
            ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, c);
         }
      }
      ctx->lpVtbl->Flush(ctx);
      t_work[pass] = now_ms() - t0;
      if (!ok) {
         step_fail("cb_write (Map WRITE_DISCARD) failed");
         break;
      }
      step_ok();

      snprintf(sname, sizeof(sname), "donotwait pass %d: CopyResource -> staging", pass + 1);
      step_begin(sname);
      t0 = now_ms();
      ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)rt);
      t_copy[pass] = now_ms() - t0;
      step_ok();

      memset(&m, 0, sizeof(m));
      if (pass == 0) {
         snprintf(sname, sizeof(sname), "donotwait pass 1: Map(READ, DO_NOT_WAIT)");
         step_begin(sname);
         tp = now_ms();
         mr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
         t_first = now_ms() - tp;
         first_hr = mr;
         polls = 1;
         if (mr == DXGI_ERROR_WAS_STILL_DRAWING) {
            busy_seen = 1;
            while (mr == DXGI_ERROR_WAS_STILL_DRAWING && now_ms() - tp < 20000.0) {
               Sleep(1);
               mr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
               polls++;
            }
         }
         t_ready = now_ms() - tp;
         if (first_hr != S_OK && first_hr != DXGI_ERROR_WAS_STILL_DRAWING) {
            ok = 0;
            step_fail("first Map(DO_NOT_WAIT) returned neither S_OK nor DXGI_ERROR_WAS_STILL_DRAWING");
            printf("    hr=0x%08lx\n", (unsigned long)first_hr);
         } else if (t_first >= 250.0) {
            ok = 0;
            step_fail("Map(DO_NOT_WAIT) blocked (first call took >= 250 ms)");
         } else if (FAILED(mr) || m.pData == NULL) {
            ok = 0;
            step_fail("polling Map(DO_NOT_WAIT) never succeeded within 20 s");
            printf("    hr=0x%08lx polls=%u\n", (unsigned long)mr, polls);
         } else {
            step_ok();
         }
      } else {
         step_begin("donotwait pass 2: Map(READ, 0) blocking");
         tp = now_ms();
         mr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
         t_block = now_ms() - tp;
         block_hr = mr;
         if (FAILED(mr) || m.pData == NULL) {
            ok = 0;
            step_fail("blocking Map(READ) failed");
            printf("    hr=0x%08lx\n", (unsigned long)mr);
         } else {
            step_ok();
         }
      }

      if (ok) {
         for (unsigned y = 0; y < DNW_SIZE && ok; y++) {
            for (unsigned x = 0; x < DNW_SIZE; x++) {
               const unsigned char *px = (const unsigned char *)m.pData + (size_t)y * m.RowPitch + (size_t)x * 4;
               if (px_bad(px, want)) {
                  bad_px(pass == 0 ? "donotwait pass 1" : "donotwait pass 2", x, y, px, want,
                         (const unsigned char *)m.pData + (size_t)y * m.RowPitch);
                  ok = 0;
                  break;
               }
            }
         }
      }
      if (m.pData != NULL) {
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
      }
   }

   printf("    donotwait: pass1 GPU work+Flush %.1f ms, CopyResource %.1f ms; first Map(DO_NOT_WAIT) hr=0x%08lx after "
          "%.2f ms (%s), polls=%u, ready after %.1f ms; pass2 GPU work+Flush %.1f ms, CopyResource %.1f ms, blocking "
          "Map hr=0x%08lx after %.1f ms\n",
          t_work[0], t_copy[0], (unsigned long)first_hr, t_first,
          busy_seen ? "WAS_STILL_DRAWING seen, polled to success"
                    : "S_OK at once: the GPU was already done -- expected where the staging copy is synchronous",
          polls, t_ready, t_work[1], t_copy[1], (unsigned long)block_hr, t_block);
   count(ok, "donotwait");

   if (stg != NULL) {
      stg->lpVtbl->Release(stg);
   }
   if (rtv != NULL) {
      rtv->lpVtbl->Release(rtv);
   }
   if (rt != NULL) {
      rt->lpVtbl->Release(rt);
   }
   kit_free(&k);
}


/* -d2dtext：D2D 与 DirectWrite 的文字链。开发板上开始菜单放到本驱动上时图标在、文字与字体图标全部不显示
 * （位图、亚克力、圆角都正常，退回 WARP 后全部恢复）。
 * D2D 起手 CheckFormatSupport(A8_UNORM) 与 (R8_UNORM)；预建 27 个 BlendState（含 (ONE,INV_SRC_ALPHA)
 * 预乘与 (SRC1_ALPHA,INV_SRC1_ALPHA) 双源）与点/线两套采样器；每段文字配 R8_UINT typed BUFFER 的 SRV
 * （字形数据）+ 一张 B8G8R8A8 中间纹理（灰度 256x80、ClearType 1024x20）的 SRV1；ClearType 另走一次
 * CreateVS/CreatePS（PS 是 18 个 LD 纹素取 + 整数地址运算的 mask 生成器）。
 * 14 项（会话 0 可运行，不建窗口；BGRA 设备在选中适配器上另建，主流程 FL 循环不动）：
 *   d2d_device   BGRA 设备（FL 11_1→10_0 逐个试，首个成功即用；D2D 互操作要求 BGRA_SUPPORT）。
 *   d2d_a8_upload  A8_UNORM 64x64：整张 UpdateSubresource 写 x 渐变，再子框 (8,8)-(40,40) 写 0xC0 →
 *     staging 读回逐字节核（窄格式子框上传 + 行距语义，D2D 字形图集上传同路；不依赖 d3dcompiler）。
 *   d2d_a8_sample  同一张纹理 SRV → PS 读 .a 输出灰阶 → RT 读回（A8 采样通道语义 (0,0,0,A)）。
 *   d2d_buf_load  R8_UINT BUFFER 64B：UpdateSubresource 图案 → staging 直读核上传，再 PS Buffer.Load
 *     画灰阶核采样（D2D 字形缓冲同路）。
 *   d2d_blend  (ONE,INV_SRC_ALPHA) 预乘画半白 → 128 灰（D2D 灰度文字合成同式）。
 *   d2d_dualsrc  双输出 PS + (SRC1_ALPHA,INV_SRC1_ALPHA) → 128 灰（D2D ClearType 合成同式；混合建不出 SKIP）。
 *   d2d_int_attr  纯整数顶点格式（R16G16_SINT ×4 + R32_SINT 实例数据）交给整数 VS：I2F 出坐标、原样经
 *     nointerpolation uint 给 PS → 中心 0x80 灰（D2D 画字 VS 的输入布局）。
 *   d2d_gray / d2d_clear / d2d_icon  真 D2D + DirectWrite（中英文灰度 / 中英文 ClearType / Segoe MDL2
 *     Assets 电源字形 E7E8）画到 512x512 离屏位图 → 读回 → 文字区非背景像素数不少于阈值且空白区干净才 PASS。
 *   d2d_bold / d2d_italic  同 d2d_gray，字重 700 / 斜体样式（DirectWrite CreateTextFormat 的 weight / style）。
 *   d2d_emoji  Segoe UI Emoji 的三个彩色表情（U+1F600 U+1F44D U+2764）带
 *     D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT（=4）画灰度抗锯齿，判文字像素与彩色像素（max-min 分量差）
 *     两道阈值——单色退回（表情画成黑影）是彩色字形链没有走通的样子。
 *   d2d_warpdiff  同一六条带合成画面（灰度 / ClearType / 图标 / 粗体 / 斜体 / 彩色表情）在本设备与
 *     D3D_DRIVER_TYPE_WARP 的 BGRA 设备各画一遍，读回逐像素逐分量比对：分量差 > 2 的像素不超过全图的
 *     1/400 才 PASS，超限打印差异区域（外接框）与前若干个像素的两侧值。WARP 在同一运行时同一字体下渲染
 *     同一条命令流，本设备画错（不出字 / 错色 / 错位）都会在这里现形；-warp 自比时恒 0 差异。
 * 着色器项缺 d3dcompiler_47.dll 时 SKIP；d2d1.dll / dwrite.dll 取不到时三项 D2D 画 SKIP。
 * 电脑上用 -d2dtext -swdll <x64 版驱动>（RK_D3D10_FAKE_SCREEN=pan10）运行，即本驱动 11.1 前端对 WARP 的
 * 全链比对。 */
#define D2D_W 512u
#define D2D_H 512u
#define D2D_MIN_TEXT_PX 150u /* WARP 实测：灰度约 4200、ClearType 约 5100、图标约 900；阈值取零头 */
#define D2D_BG_TOL 20u       /* 背景黑 (0,0,0,255)：max(R,G,B) > 20 即非背景（含 ClearType 彩边） */
#define D2D_MIN_EMOJI_PX 200u    /* 彩色表情：非背景像素阈值（WARP 三个表情约数千，取零头） */
#define D2D_MIN_EMOJI_COLOR 100u /* 彩色像素阈值：max-min 分量差 > 30 才算彩色，单色退回时为 0 */
#define D2D_WARP_TOL 2u          /* 逐分量容差：D2D 同命令流同字体，两侧应逐位相同，留 ±2 给内部舍入 */
#define D2D_WARP_MAX_PX ((D2D_W * D2D_H) / 400u) /* 差异像素上限 = 全图的 1/400 */

/* d2d1 / dwrite 全 C 调用（不链 lib，LoadLibrary 动态取；虚表序号是电脑上实测对照出来的：
 * 真头文件对象与自定义槽位调用逐个人工比对。Factory1::CreateDevice=17、
 * Device::CreateDeviceContext=4、RT::CreateSolidColorBrush=8/DrawText=27/SetTextAntialiasMode=34/Clear=47/
 * BeginDraw=48/EndDraw=49、DC::CreateBitmapFromDxgiSurface=62/SetTarget=74、DWFactory::CreateTextFormat=15；
 * 注意 ID2D1Resource::GetFactory 占一格，RenderTarget / DeviceContext 的槽位都比"按自身方法数数"多 1。 */
typedef struct {
   float r, g, b, a;
} d2d_color_t;
typedef struct {
   float left, top, right, bottom;
} d2d_rect_t;
typedef struct {
   DXGI_FORMAT format;
   int alphaMode;
} d2d_pixel_format_t;
typedef struct {
   d2d_pixel_format_t pixelFormat;
   float dpiX, dpiY;
   unsigned bitmapOptions;
   void *colorContext;
} d2d_bitmap_props_t;
typedef struct {
   int debugLevel;
} d2d_factory_opts_t;
typedef struct {
   void *slot[96];
} d2d_vtbl_t;
typedef struct {
   d2d_vtbl_t *lpVtbl;
} d2d_obj_t;

static const GUID IID_ID2D1Factory1_S845 = { 0xbb12d362, 0xdaee, 0x4b9a,
   { 0xaa, 0x1d, 0x14, 0xba, 0x40, 0x1c, 0xfa, 0x1f } };
static const GUID IID_IDWriteFactory_S845 = { 0xb859ee5a, 0xd838, 0x4b5b,
   { 0xa2, 0xe8, 0x1a, 0xdc, 0x7d, 0x93, 0xdb, 0x48 } };

typedef HRESULT(WINAPI *PFN_D2D1CREATEFACTORY)(unsigned factoryType, REFIID riid,
                                               const d2d_factory_opts_t *opts, void **factory);
typedef HRESULT(WINAPI *PFN_DWRITECREATEFACTORY)(unsigned factoryType, REFIID riid, IUnknown **factory);

typedef struct {
   PFN_D2D1CREATEFACTORY createFactory;
   PFN_DWRITECREATEFACTORY writeFactory;
   d2d_obj_t *d2dFactory;
   d2d_obj_t *dwFactory;
   d2d_obj_t *d2dDevice;
   d2d_obj_t *d2dCtx;
   d2d_obj_t *brush;
   ID3D11Texture2D *target;
   HMODULE d2d1, dw;
} d2d_t;

typedef HRESULT(STDMETHODCALLTYPE *PFN_D2D_CREATEDEVICE)(void *self, void *dxgiDev, void **d2dDev);
typedef HRESULT(STDMETHODCALLTYPE *PFN_D2D_CREATECTX)(void *self, unsigned opts, void **ctx);
typedef HRESULT(STDMETHODCALLTYPE *PFN_D2D_CREATEBITMAPDXGI)(void *self, void *surf,
                                                            const d2d_bitmap_props_t *props,
                                                            void **bmp);
typedef void(STDMETHODCALLTYPE *PFN_D2D_SETTARGET)(void *self, void *img);
typedef HRESULT(STDMETHODCALLTYPE *PFN_D2D_SOLIDBRUSH)(void *self, const d2d_color_t *color,
                                                      const void *props, void **brush);
typedef void(STDMETHODCALLTYPE *PFN_D2D_SETTAAMODE)(void *self, unsigned mode);
typedef void(STDMETHODCALLTYPE *PFN_D2D_BEGINDRAW)(void *self);
typedef void(STDMETHODCALLTYPE *PFN_D2D_CLEAR)(void *self, const d2d_color_t *color);
typedef void(STDMETHODCALLTYPE *PFN_D2D_DRAWTEXT)(void *self, const WCHAR *str, unsigned len, void *fmt,
                                                 const d2d_rect_t *rect, void *brush, unsigned opts,
                                                 unsigned measuring);
typedef HRESULT(STDMETHODCALLTYPE *PFN_D2D_ENDDRAW)(void *self, void *tag1, void *tag2);
typedef HRESULT(STDMETHODCALLTYPE *PFN_DW_TEXTFORMAT)(void *self, const WCHAR *family, void *collection,
                                                      int weight, int style, int stretch, float size,
                                                      const WCHAR *locale, void **fmt);
typedef ULONG(STDMETHODCALLTYPE *PFN_D2D_RELEASE)(void *self);
#define D2D_VCALL(obj, idx, F, ...) (((F)(uintptr_t)((d2d_obj_t *)(obj))->lpVtbl->slot[idx])(obj, __VA_ARGS__))
#define D2D_RELEASE(o)                                                                              \
   do {                                                                                             \
      if ((o) != NULL)                                                                              \
         ((PFN_D2D_RELEASE)(uintptr_t)((d2d_obj_t *)(o))->lpVtbl->slot[2])(o);                      \
   } while (0)

/* -d2dtext 的六条带条目表（文本用码点写，与源文件编码无关）：
 * 0x4E2D=中 0x6587=文 0xE7E8=MDL2 电源字形；表情 U+1F600 笑脸、U+1F44D 点赞、
 * U+2764 红心（Segoe UI Emoji 彩色字形）。逐项判据用同一张表；d2d_warpdiff 的合成
 * 画面按表逐条画（一次 BeginDraw，开头 Clear 一次）。 */
typedef struct {
   const char *name;
   unsigned aa;          /* 2 = 灰度抗锯齿（D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE），1 = ClearType */
   const WCHAR *fam;
   float size;
   int weight, style;    /* DirectWrite 的字重 / 样式（400/700、0/1） */
   unsigned opts;        /* DrawText options（4 = ENABLE_COLOR_FONT，彩色表情） */
   const WCHAR *text;
   unsigned len;
   const d2d_rect_t *rect;
   unsigned min_px;      /* 文字像素阈值 */
   unsigned min_col;     /* 彩色像素阈值（0 = 不判彩色） */
} d2d_item_t;

static const WCHAR t_gray_d2d[] = { 'H', 'e', 'l', 'l', 'o', ' ', 0x4E2D, 0x6587, ' ', 'g', 'r',
                                    'a', 'y', 0 };
static const WCHAR t_clear_d2d[] = { 'H', 'e', 'l', 'l', 'o', ' ', 0x4E2D, 0x6587, ' ', 'c', 'l',
                                     'e', 'a', 'r', 0 };
static const WCHAR t_icon_d2d[] = { 0xE7E8, 0 };
static const WCHAR t_bold_d2d[] = { 'H', 'e', 'l', 'l', 'o', ' ', 0x4E2D, 0x6587, ' ', 'b', 'o',
                                    'l', 'd', 0 };
static const WCHAR t_italic_d2d[] = { 'H', 'e', 'l', 'l', 'o', ' ', 0x4E2D, 0x6587, ' ', 'i', 't',
                                      'a', 'l', 'i', 'c', 0 };
/* U+1F600 / U+1F44D 超出 16 位，按 UTF-16 代理对写（D83D DE00 / D83D DC4D） */
static const WCHAR t_emoji_d2d[] = { 0xD83D, 0xDE00, ' ', 0xD83D, 0xDC4D, ' ', 0x2764, 0 };
static const WCHAR fam_ui_d2d[] = { 'S', 'e', 'g', 'o', 'e', ' ', 'U', 'I', 0 };
static const WCHAR fam_icon_d2d[] = { 'S', 'e', 'g', 'o', 'e', ' ', 'M', 'D', 'L', '2', ' ',
                                      'A', 's', 's', 'e', 't', 's', 0 };
static const WCHAR fam_emoji_d2d[] = { 'S', 'e', 'g', 'o', 'e', ' ', 'U', 'I', ' ', 'E', 'm', 'o',
                                       'j', 'i', 0 };
static const d2d_rect_t r_gray_d2d = { 10.0f, 10.0f, 500.0f, 90.0f };
static const d2d_rect_t r_clear_d2d = { 10.0f, 100.0f, 500.0f, 180.0f };
static const d2d_rect_t r_icon_d2d = { 10.0f, 190.0f, 100.0f, 250.0f };
static const d2d_rect_t r_bold_d2d = { 10.0f, 260.0f, 500.0f, 330.0f };
static const d2d_rect_t r_italic_d2d = { 10.0f, 340.0f, 500.0f, 410.0f };
static const d2d_rect_t r_emoji_d2d = { 10.0f, 420.0f, 500.0f, 490.0f };

static const d2d_item_t d2d_items[6] = {
   { "d2d_gray", 2, fam_ui_d2d, 32.0f, 400, 0, 0, t_gray_d2d, 13, &r_gray_d2d, D2D_MIN_TEXT_PX, 0 },
   { "d2d_clear", 1, fam_ui_d2d, 32.0f, 400, 0, 0, t_clear_d2d, 14, &r_clear_d2d, D2D_MIN_TEXT_PX, 0 },
   { "d2d_icon", 2, fam_icon_d2d, 40.0f, 400, 0, 0, t_icon_d2d, 1, &r_icon_d2d, D2D_MIN_TEXT_PX, 0 },
   { "d2d_bold", 2, fam_ui_d2d, 32.0f, 700, 0, 0, t_bold_d2d, 13, &r_bold_d2d, D2D_MIN_TEXT_PX, 0 },
   { "d2d_italic", 2, fam_ui_d2d, 32.0f, 400, 1, 0, t_italic_d2d, 15, &r_italic_d2d, D2D_MIN_TEXT_PX, 0 },
   { "d2d_emoji", 2, fam_emoji_d2d, 36.0f, 400, 0, 4, t_emoji_d2d, 7, &r_emoji_d2d, D2D_MIN_EMOJI_PX, D2D_MIN_EMOJI_COLOR },
};

/* d2d_warpdiff 的合成画面。d2d_setup 已把 512x512 目标位图接好；
 * 这里一次 BeginDraw、开头 Clear 黑一次，按 d2d_items 逐条 SetTextAntialiasMode +
 * CreateTextFormat + DrawText（各画各的条带），EndDraw 后读回。返回图像（调用方 free），
 * 失败回 NULL。fmt 逐条建逐条放，与 d2d_draw_one 同一套虚表序号。 */
static unsigned char *
d2d_draw_scene(d2d_t *d, ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   static const WCHAR loc_us[] = { 'e', 'n', '-', 'u', 's', 0 };
   d2d_color_t black = { 0.0f, 0.0f, 0.0f, 1.0f };
   HRESULT hr;
   int i;

   D2D_VCALL(d->d2dCtx, 48, PFN_D2D_BEGINDRAW);
   D2D_VCALL(d->d2dCtx, 47, PFN_D2D_CLEAR, &black);
   for (i = 0; i < 6; i++) {
      const d2d_item_t *it = &d2d_items[i];
      void *fmt = NULL;
      if (g_swmod != NULL && i == 5) {
         continue;   /* 软件屏跳过表情条带，与前一项相同：softpipe 的 TGSI 断言 */
      }
      hr = D2D_VCALL(d->dwFactory, 15, PFN_DW_TEXTFORMAT, it->fam, NULL, it->weight, it->style,
                     5, it->size, loc_us, &fmt);
      if (FAILED(hr) || !fmt) {
         printf("    (scene %s) CreateTextFormat failed hr=0x%08lx\n", it->name,
                (unsigned long)hr);
         D2D_VCALL(d->d2dCtx, 49, PFN_D2D_ENDDRAW, NULL, NULL);
         return NULL;
      }
      D2D_VCALL(d->d2dCtx, 34, PFN_D2D_SETTAAMODE, it->aa);
      D2D_VCALL(d->d2dCtx, 27, PFN_D2D_DRAWTEXT, it->text, it->len, fmt, it->rect, d->brush,
                it->opts, 0u);
      D2D_RELEASE(fmt);
   }
   hr = D2D_VCALL(d->d2dCtx, 49, PFN_D2D_ENDDRAW, NULL, NULL);
   if (FAILED(hr)) {
      printf("    (scene) EndDraw failed hr=0x%08lx\n", (unsigned long)hr);
      return NULL;
   }
   {
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(dev, ctx, d->target, &w, &h);
      if (img && (w != D2D_W || h != D2D_H)) {
         printf("    (scene) unexpected size %ux%u\n", w, h);
         free(img);
         return NULL;
      }
      return img;
   }
}

/* d2d1.dll / dwrite.dll 动态取；取不到返回 0（调用方 SKIP）。IID_ 之外的 GUID 本文件自带（见上）。 */
static int
d2d_load(d2d_t *d)
{
   memset(d, 0, sizeof(*d));
   d->d2d1 = LoadLibraryA("d2d1.dll");
   d->dw = LoadLibraryA("dwrite.dll");
   if (!d->d2d1 || !d->dw) {
      printf("    D2D/DWrite unavailable (d2d1.dll %s, dwrite.dll %s)\n", d->d2d1 ? "ok" : "MISSING",
             d->dw ? "ok" : "MISSING");
      return 0;
   }
   d->createFactory =
       (PFN_D2D1CREATEFACTORY)(void *)(uintptr_t)GetProcAddress(d->d2d1, "D2D1CreateFactory");
   d->writeFactory =
       (PFN_DWRITECREATEFACTORY)(void *)(uintptr_t)GetProcAddress(d->dw, "DWriteCreateFactory");
   if (!d->createFactory || !d->writeFactory) {
      printf("    D2D1CreateFactory/DWriteCreateFactory entry missing\n");
      return 0;
   }
   {
      HRESULT hr = d->createFactory(0 /* SINGLE_THREADED */, &IID_ID2D1Factory1_S845, NULL,
                                    (void **)&d->d2dFactory);
      if (FAILED(hr) || !d->d2dFactory) {
         printf("    D2D1CreateFactory failed hr=0x%08lx\n", (unsigned long)hr);
         return 0;
      }
      hr = d->writeFactory(0 /* SHARED */, &IID_IDWriteFactory_S845, (IUnknown **)&d->dwFactory);
      if (FAILED(hr) || !d->dwFactory) {
         printf("    DWriteCreateFactory failed hr=0x%08lx\n", (unsigned long)hr);
         return 0;
      }
   }
   return 1;
}

static void
d2d_free(d2d_t *d)
{
   D2D_RELEASE(d->brush);
   if (d->target) {
      d->target->lpVtbl->Release(d->target);
   }
   D2D_RELEASE(d->d2dCtx);
   D2D_RELEASE(d->d2dDevice);
   D2D_RELEASE(d->dwFactory);
   D2D_RELEASE(d->d2dFactory);
   if (d->d2d1) {
      FreeLibrary(d->d2d1);
   }
   if (d->dw) {
      FreeLibrary(d->dw);
   }
   memset(d, 0, sizeof(*d));
}

/* 在 bgra 设备上建 D2D 上下文 + 512x256 离屏目标 + 白刷；成功返回 1。 */
static int
d2d_setup(d2d_t *d, ID3D11Device *bgraDev)
{
   HRESULT hr;
   IDXGIDevice *dxgiDev = NULL;
   IDXGISurface *surf = NULL;
   d2d_bitmap_props_t bp;
   d2d_color_t white = { 1.0f, 1.0f, 1.0f, 1.0f };
   void *bmp = NULL;
   hr = bgraDev->lpVtbl->QueryInterface(bgraDev, &IID_IDXGIDevice, (void **)&dxgiDev);
   if (FAILED(hr) || !dxgiDev) {
      printf("    QI IDXGIDevice failed hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   hr = D2D_VCALL(d->d2dFactory, 17, PFN_D2D_CREATEDEVICE, dxgiDev, (void **)&d->d2dDevice);
   dxgiDev->lpVtbl->Release(dxgiDev);
   if (FAILED(hr) || !d->d2dDevice) {
      printf("    ID2D1Factory1::CreateDevice failed hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   hr = D2D_VCALL(d->d2dDevice, 4, PFN_D2D_CREATECTX, 0u /* NONE */, (void **)&d->d2dCtx);
   if (FAILED(hr) || !d->d2dCtx) {
      printf("    CreateDeviceContext failed hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = D2D_W;
      td.Height = D2D_H;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      /* D2D 互操作实测：CreateBitmapFromDxgiSurface 要求表面同时带 SHADER_RESOURCE，
       * 只报 RENDER_TARGET 会回 E_INVALIDARG（PC 对照程序验过） */
      td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      hr = bgraDev->lpVtbl->CreateTexture2D(bgraDev, &td, NULL, &d->target);
      if (FAILED(hr) || !d->target) {
         printf("    target CreateTexture2D failed hr=0x%08lx\n", (unsigned long)hr);
         return 0;
      }
      hr = d->target->lpVtbl->QueryInterface(d->target, &IID_IDXGISurface, (void **)&surf);
      if (FAILED(hr) || !surf) {
         printf("    QI IDXGISurface failed hr=0x%08lx\n", (unsigned long)hr);
         return 0;
      }
   }
   bp.pixelFormat.format = DXGI_FORMAT_B8G8R8A8_UNORM;
   bp.pixelFormat.alphaMode = 1; /* PREMULTIPLIED */
   bp.dpiX = 96.0f;
   bp.dpiY = 96.0f;
   bp.bitmapOptions = 1; /* TARGET */
   bp.colorContext = NULL;
   hr = D2D_VCALL(d->d2dCtx, 62, PFN_D2D_CREATEBITMAPDXGI, surf, &bp, &bmp);
   surf->lpVtbl->Release(surf);
   if (FAILED(hr) || !bmp) {
      printf("    CreateBitmapFromDxgiSurface failed hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   D2D_VCALL(d->d2dCtx, 74, PFN_D2D_SETTARGET, bmp);
   D2D_RELEASE(bmp);
   hr = D2D_VCALL(d->d2dCtx, 8, PFN_D2D_SOLIDBRUSH, &white, NULL, (void **)&d->brush);
   if (FAILED(hr) || !d->brush) {
      printf("    CreateSolidColorBrush failed hr=0x%08lx\n", (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 一段 D2D 文字：aaMode 1=CLEARTYPE 2=GRAYSCALE；bgdirty 记空白区脏像素；画失败返回 ~0u。 */
static unsigned
d2d_draw_one(d2d_t *d, ID3D11Device *bgraDev, ID3D11DeviceContext *bgraCtx, unsigned aaMode,
             const WCHAR *family, float size, int weight, int style, unsigned drawOpts,
             const WCHAR *text, unsigned textLen, const d2d_rect_t *rect, unsigned *bgdirty,
             unsigned *colored)
{
   void *fmt = NULL;
   d2d_color_t black = { 0.0f, 0.0f, 0.0f, 1.0f };
   HRESULT hr;
   unsigned w = 0, h = 0, x, y, n = 0, dirt = 0, colr = 0;
   unsigned char *img = NULL;
   static const WCHAR loc_us[] = { 'e', 'n', '-', 'u', 's', 0 };
   /* weight / style 进 DirectWrite 的 CreateTextFormat（400/700、0/1 =
    * DWRITE_FONT_WEIGHT_NORMAL/BOLD、DWRITE_FONT_STYLE_NORMAL/ITALIC）；drawOpts 进
    * RT::DrawText 的 options（4 = D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT，彩色表情用）。 */
   hr = D2D_VCALL(d->dwFactory, 15, PFN_DW_TEXTFORMAT, family, NULL, weight, style, 5, size,
                  loc_us, &fmt);
   if (FAILED(hr) || !fmt) {
      printf("    CreateTextFormat failed hr=0x%08lx\n", (unsigned long)hr);
      return ~0u;
   }
   D2D_VCALL(d->d2dCtx, 34, PFN_D2D_SETTAAMODE, aaMode);
   D2D_VCALL(d->d2dCtx, 48, PFN_D2D_BEGINDRAW);
   D2D_VCALL(d->d2dCtx, 47, PFN_D2D_CLEAR, &black);
   D2D_VCALL(d->d2dCtx, 27, PFN_D2D_DRAWTEXT, text, textLen, fmt, rect, d->brush, drawOpts, 0u);
   hr = D2D_VCALL(d->d2dCtx, 49, PFN_D2D_ENDDRAW, NULL, NULL);
   D2D_RELEASE(fmt);
   if (FAILED(hr)) {
      printf("    EndDraw failed hr=0x%08lx\n", (unsigned long)hr);
      return ~0u;
   }
   img = snap_rgba(bgraDev, bgraCtx, d->target, &w, &h);
   if (!img) {
      return ~0u;
   }
   for (y = (unsigned)rect->top; y < (unsigned)rect->bottom && y < h; y++) {
      for (x = (unsigned)rect->left; x < (unsigned)rect->right && x < w; x++) {
         const unsigned char *px = img + ((size_t)y * w + x) * 4;
         unsigned m = px[0] > px[1] ? px[0] : px[1];
         unsigned lo = px[0] < px[1] ? px[0] : px[1];
         m = px[2] > m ? px[2] : m;
         lo = px[2] < lo ? px[2] : lo;
         if (m > D2D_BG_TOL) {
            n++;
            /* 彩色像素：分量差 > 30（ClearType 的彩边也在 30 上下、灰度字恒 0；
             * 表情项判它，防字形链退化成单色剪影） */
            if (m - lo > 30) {
               colr++;
            }
         }
      }
   }
   /* 空白区（底部无字条带）必须干净，否则整幅被洗白也算不出字 */
   for (y = D2D_H - 6; y < h; y++) {
      for (x = D2D_W / 2; x < w; x++) {
         const unsigned char *px = img + ((size_t)y * w + x) * 4;
         unsigned m = px[0] > px[1] ? px[0] : px[1];
         m = px[2] > m ? px[2] : m;
         if (m > D2D_BG_TOL) {
            dirt++;
         }
      }
   }
   free(img);
   *bgdirty = dirt;
   *colored = colr;
   return n;
}

#define HLSL_PS_A8 "Texture2D<float4> g_tex : register(t0);\n"                                   \
   "float4 ps_a8(float4 p : SV_Position) : SV_Target {\n"                                        \
   "  float a = g_tex.Load(int3((int)p.x, (int)p.y, 0)).a;\n"                                    \
   "  return float4(a, a, a, 1.0f); }\n"
#define HLSL_PS_BUF "Buffer<uint> g_buf : register(t0);\n"                                       \
   "float4 ps_buf(float4 p : SV_Position) : SV_Target {\n"                                        \
   "  uint idx = (uint)p.y * 64u + (uint)p.x;\n"                                                 \
   "  float f = ((float)(g_buf.Load(idx) & 0xffu)) / 255.0f;\n"                                   \
   "  return float4(f, f, f, 1.0f); }\n"
#define HLSL_PS_HALF "float4 ps_half(float4 p : SV_Position) : SV_Target {\n"                     \
   "  return float4(0.5f, 0.5f, 0.5f, 0.5f); }\n"
#define HLSL_PS_DS "struct DSOUT { float4 c0 : SV_Target0; float4 c1 : SV_Target1; };\n"          \
   "DSOUT ps_ds(float4 p : SV_Position) {\n"                                                     \
   "  DSOUT o; o.c0 = float4(1.0f, 1.0f, 1.0f, 1.0f);\n"                                          \
   "  o.c1 = float4(0.0f, 0.0f, 0.0f, 0.5f); return o; }\n"
/* D2D 画字的 VS 输入全是纯整数顶点格式（R16G16_SINT ×4 + R32_SINT 实例数据），
 * 这里复刻同一形状：R16G16_SINT 的全屏三角坐标 → I2F，R32_SINT 实例值原样经 flat 变量给 PS 出灰。 */
#define HLSL_VOI "struct VOI { float4 p : SV_Position; nointerpolation uint v : TEXCOORD0; };\n"
#define HLSL_VS_INT HLSL_VOI                                                                     \
   "VOI vs_int(int2 pos : POSITION, int val : TEXCOORD0) {\n"                                    \
   "  VOI o; o.p = float4((float2)pos, 0.0f, 1.0f); o.v = (uint)val; return o; }\n"
#define HLSL_PS_INT HLSL_VOI                                                                     \
   "float4 ps_int(VOI i) : SV_Target { float f = (float)(i.v & 0xffu) / 255.0f;\n"              \
   "  return float4(f, f, f, 1.0f); }\n"

/* 手工 PS 编译 + 建对象；编不出返回 NULL（调用方 SKIP）。 */
static ID3D11PixelShader *
d2d_compile_ps(ID3D11Device *dev, const char *src, const char *entry)
{
   ID3DBlob *code = compile_hlsl(src, entry, "ps_4_0");
   ID3D11PixelShader *ps = NULL;
   HRESULT hr;
   if (!code) {
      return NULL;
   }
   hr = dev->lpVtbl->CreatePixelShader(dev, code->lpVtbl->GetBufferPointer(code),
                                       code->lpVtbl->GetBufferSize(code), NULL, &ps);
   code->lpVtbl->Release(code);
   if (FAILED(hr) || !ps) {
      printf("    CreatePixelShader(%s) failed hr=0x%08lx\n", entry, (unsigned long)hr);
      return NULL;
   }
   return ps;
}

/* 64x64 RT 中心 32x32 是否全为 want（±1）；打首个坏点 */
static int
d2d_check_center(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *rt,
                 const unsigned char want[4], const char *item)
{
   unsigned w = 0, h = 0, x, y, ok = 1;
   unsigned char *img = snap_rgba(dev, ctx, rt, &w, &h);
   if (!img) {
      return 0;
   }
   for (y = 16; y < 48 && ok; y++) {
      for (x = 16; x < 48 && ok; x++) {
         if (px_bad(img + ((size_t)y * w + x) * 4, want)) {
            bad_px(item, x, y, img + ((size_t)y * w + x) * 4, want, img);
            ok = 0;
         }
      }
   }
   free(img);
   return ok;
}

static void
run_d2dtext(IDXGIAdapter1 *ad, ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   static const D3D_FEATURE_LEVEL tryfl[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                              D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
   ID3D11Device *bdev = NULL;
   ID3D11DeviceContext *bctx = NULL;
   unsigned fi, x, y;
   kit_t k;
   int ks;
   d2d_t d;
   int have_d2d = 0;
   ID3D11Texture2D *a8tex = NULL;

   step_begin("d2dtext: BGRA device");
   for (fi = 0; fi < sizeof(tryfl) / sizeof(tryfl[0]); fi++) {
      D3D_FEATURE_LEVEL got = 0;
      ID3D11Device *bd = NULL;
      ID3D11DeviceContext *bc = NULL;
      HRESULT hr;
      if (g_fl10 && tryfl[fi] != D3D_FEATURE_LEVEL_10_0) { /* -fl10：仅试 10_0（开发板上 Mali 的档） */
         continue;
      }
      /* 不带 -swdll 时按选中适配器 + UNKNOWN 建设备 */
      hr = probe_create_device(ad, D3D11_CREATE_DEVICE_BGRA_SUPPORT, &tryfl[fi], 1, &bd, &got, &bc);
      printf("    BGRA FL %s -> hr=0x%08lx\n", fl_name(tryfl[fi]), (unsigned long)hr);
      if (SUCCEEDED(hr) && bd) {
         bdev = bd;
         bctx = bc;
         break;
      }
      if (bc) {
         bc->lpVtbl->Release(bc);
      }
      if (bd) {
         bd->lpVtbl->Release(bd);
      }
   }
   if (bdev) {
      step_ok();
   }
   count(bdev != NULL, "d2d_device");

   /* ---- 隔离项（主设备，不依赖 D2D） ---- */
   ks = kit_ready(&k, dev, ctx);
   if (ks < 0) {
      step_fail("draw kit (resource / shader creation) failed");
      count(0, "d2d_a8_upload");
      count(0, "d2d_a8_sample");
      count(0, "d2d_buf_load");
      count(0, "d2d_blend");
      count(0, "d2d_dualsrc");
      count(0, "d2d_int_attr");
   } else {
      /* d2d_a8_upload：A8 整张渐变 + 子框 0xC0，staging 直读逐字节核 */
      step_begin("d2d_a8_upload");
      {
         D3D11_TEXTURE2D_DESC td;
         unsigned char full[64 * 64], sub[32 * 32];
         unsigned ok = 1;
         ID3D11Texture2D *stg = NULL;
         D3D11_BOX box;
         for (y = 0; y < 64; y++) {
            for (x = 0; x < 64; x++) {
               full[y * 64 + x] = (unsigned char)(x * 4);
            }
         }
         memset(sub, 0xC0, sizeof(sub));
         memset(&td, 0, sizeof(td));
         td.Width = 64;
         td.Height = 64;
         td.MipLevels = 1;
         td.ArraySize = 1;
         td.Format = DXGI_FORMAT_A8_UNORM;
         td.SampleDesc.Count = 1;
         td.Usage = D3D11_USAGE_DEFAULT;
         td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
         ok = SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &a8tex)) && a8tex != NULL;
         if (!ok) {
            step_fail("CreateTexture2D (A8 64x64) failed");
         } else {
            ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)a8tex, 0, NULL, full, 64, 0);
            box.left = 8;
            box.top = 8;
            box.front = 0;
            box.right = 40;
            box.bottom = 40;
            box.back = 1;
            ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)a8tex, 0, &box, sub, 32, 0);
            td.Usage = D3D11_USAGE_STAGING;
            td.BindFlags = 0;
            td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            ok = SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &stg)) && stg != NULL;
            if (!ok) {
               step_fail("CreateTexture2D (A8 staging) failed");
            } else {
               D3D11_MAPPED_SUBRESOURCE m;
               memset(&m, 0, sizeof(m));
               ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)a8tex);
               ok = SUCCEEDED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m)) &&
                    m.pData != NULL;
               if (!ok) {
                  step_fail("Map (A8 staging, READ) failed");
               } else {
                  for (y = 0; y < 64 && ok; y++) {
                     const unsigned char *row =
                         (const unsigned char *)m.pData + (size_t)y * m.RowPitch;
                     for (x = 0; x < 64 && ok; x++) {
                        unsigned want =
                            (x >= 8 && x < 40 && y >= 8 && y < 40) ? 0xC0 : (x * 4) & 0xFF;
                        if (row[x] != want) {
                           printf("\n    d2d_a8_upload: px(%u,%u) got 0x%02x want 0x%02x\n", x, y,
                                  row[x], want);
                           ok = 0;
                        }
                     }
                  }
                  ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
               }
               stg->lpVtbl->Release(stg);
            }
         }
         if (ok) {
            step_ok();
         }
         count(ok, "d2d_a8_upload");
      }
      /* d2d_a8_sample：同一张纹理 SRV → PS 读 .a → RT 逐像素核 */
      step_begin("d2d_a8_sample");
      if (ks == 0) {
         printf("    no D3DCompile; SKIP\n");
         count_skip("d2d_a8_sample");
      } else {
         ID3D11PixelShader *ps = d2d_compile_ps(dev, HLSL_PS_A8, "ps_a8");
         ID3D11ShaderResourceView *srv = NULL;
         unsigned aok = a8tex != NULL && ps != NULL;
         if (aok) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sv;
            memset(&sv, 0, sizeof(sv));
            sv.Format = DXGI_FORMAT_A8_UNORM;
            sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            sv.Texture2D.MostDetailedMip = 0;
            sv.Texture2D.MipLevels = 1;
            aok = SUCCEEDED(dev->lpVtbl->CreateShaderResourceView(dev, (ID3D11Resource *)a8tex,
                                                                  &sv, &srv)) &&
                  srv != NULL;
            if (!aok) {
               step_fail("CreateShaderResourceView (A8) failed");
            }
         }
         if (aok) {
            ID3D11ShaderResourceView *nullsrv[1] = { NULL };
            unsigned w = 0, h = 0;
            unsigned char *img;
            kit_bind(&k, k.vs_full, ps);
            ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, &srv);
            ctx->lpVtbl->Draw(ctx, 3, 0);
            ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, nullsrv);
            img = snap_rgba(dev, ctx, k.rt, &w, &h);
            aok = img != NULL;
            if (aok) {
               /* 全屏三角 uv 覆盖整张 64x64：像素 (x,y) 采纹素 (x,y) */
               for (y = 0; y < h && aok; y++) {
                  for (x = 0; x < w && aok; x++) {
                     unsigned char want = (unsigned char)((x >= 8 && x < 40 && y >= 8 && y < 40)
                                                              ? 0xC0
                                                              : (x * 4) & 0xFF);
                     const unsigned char want4[4] = { want, want, want, 0xFF };
                     const unsigned char *px = img + ((size_t)y * w + x) * 4;
                     if (px_bad(px, want4)) {
                        bad_px("d2d_a8_sample", x, y, px, want4, img);
                        aok = 0;
                     }
                  }
               }
               free(img);
            } else {
               step_fail("staging readback (CopyResource / Map) failed");
            }
         }
         if (aok) {
            step_ok();
         }
         count(aok, "d2d_a8_sample");
         if (srv) {
            srv->lpVtbl->Release(srv);
         }
         if (ps) {
            ps->lpVtbl->Release(ps);
         }
      }
      if (a8tex) {
         a8tex->lpVtbl->Release(a8tex);
         a8tex = NULL;
      }
      /* d2d_buf_load：R8_UINT BUFFER 上传直读 + Buffer.Load 画出 */
      step_begin("d2d_buf_load");
      if (ks == 0) {
         printf("    no D3DCompile; SKIP\n");
         count_skip("d2d_buf_load");
      } else {
         D3D11_BUFFER_DESC bd;
         static unsigned char pat[64 * 64];
         unsigned bok = 1, i;
         ID3D11Buffer *buf = NULL, *bstg = NULL;
         ID3D11PixelShader *ps = NULL;
         ID3D11ShaderResourceView *srv = NULL;
         for (i = 0; i < 64 * 64; i++) {
            pat[i] = (unsigned char)((i * 37 + 11) & 0xFF);
         }
         memset(&bd, 0, sizeof(bd));
         bd.ByteWidth = 64 * 64;
         bd.Usage = D3D11_USAGE_DEFAULT;
         bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
         bok = SUCCEEDED(dev->lpVtbl->CreateBuffer(dev, &bd, NULL, &buf)) && buf != NULL;
         if (!bok) {
            step_fail("CreateBuffer (R8x64) failed");
         } else {
            ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)buf, 0, NULL, pat, 0, 0);
            bd.Usage = D3D11_USAGE_STAGING;
            bd.BindFlags = 0;
            bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            bok = SUCCEEDED(dev->lpVtbl->CreateBuffer(dev, &bd, NULL, &bstg)) && bstg != NULL;
            if (bok) {
               D3D11_MAPPED_SUBRESOURCE m;
               memset(&m, 0, sizeof(m));
               ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)bstg, (ID3D11Resource *)buf);
               bok = SUCCEEDED(ctx->lpVtbl->Map(ctx, (ID3D11Resource *)bstg, 0, D3D11_MAP_READ, 0,
                                                &m)) &&
                     m.pData != NULL;
               if (bok) {
                  for (i = 0; i < 64 * 64 && bok; i++) {
                     if (((const unsigned char *)m.pData)[i] != pat[i]) {
                        printf("\n    d2d_buf_load: byte %u got 0x%02x want 0x%02x (upload)\n", i,
                               ((const unsigned char *)m.pData)[i], pat[i]);
                        bok = 0;
                     }
                  }
                  ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)bstg, 0);
               } else {
                  step_fail("Map (buffer staging, READ) failed");
               }
            }
         }
         if (bok) {
            D3D11_SHADER_RESOURCE_VIEW_DESC sv;
            memset(&sv, 0, sizeof(sv));
            sv.Format = DXGI_FORMAT_R8_UINT;
            sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
            sv.Buffer.FirstElement = 0;
            sv.Buffer.NumElements = 64 * 64;
            ps = d2d_compile_ps(dev, HLSL_PS_BUF, "ps_buf");
            bok = ps != NULL &&
                  SUCCEEDED(dev->lpVtbl->CreateShaderResourceView(dev, (ID3D11Resource *)buf,
                                                                   &sv, &srv)) &&
                  srv != NULL;
            if (!bok) {
               step_fail("CreateShaderResourceView (R8 BUFFER) / ps_buf failed");
            } else {
               /* 画 64x64 全屏三角到 kit RT：像素 (x,y) 读 buf[y*64+x]（缓冲 4096 B，范围正好） */
               ID3D11ShaderResourceView *nullsrv[1] = { NULL };
               unsigned w = 0, h = 0;
               unsigned char *img;
               kit_bind(&k, k.vs_full, ps);
               ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, &srv);
               ctx->lpVtbl->Draw(ctx, 3, 0);
               ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, nullsrv);
               img = snap_rgba(dev, ctx, k.rt, &w, &h);
               bok = img != NULL;
               if (bok) {
                  for (y = 0; y < h && bok; y++) {
                     for (x = 0; x < w && bok; x++) {
                        unsigned char want = pat[y * 64 + x];
                        const unsigned char want4[4] = { want, want, want, 0xFF };
                        const unsigned char *px = img + ((size_t)y * w + x) * 4;
                        if (px_bad(px, want4)) {
                           bad_px("d2d_buf_load", x, y, px, want4, img);
                           bok = 0;
                        }
                     }
                  }
                  free(img);
               } else {
                  step_fail("staging readback (CopyResource / Map) failed");
               }
            }
         }
         if (bok) {
            step_ok();
         }
         count(bok, "d2d_buf_load");
         if (srv) {
            srv->lpVtbl->Release(srv);
         }
         if (ps) {
            ps->lpVtbl->Release(ps);
         }
         if (bstg) {
            bstg->lpVtbl->Release(bstg);
         }
         if (buf) {
            buf->lpVtbl->Release(buf);
         }
      }
      /* d2d_blend：(ONE,INV_SRC_ALPHA) 预乘半白 → 128 灰 */
      step_begin("d2d_blend");
      if (ks == 0) {
         printf("    no D3DCompile; SKIP\n");
         count_skip("d2d_blend");
      } else {
         ID3D11PixelShader *ps = d2d_compile_ps(dev, HLSL_PS_HALF, "ps_half");
         ID3D11BlendState *bs = NULL;
         unsigned lok = ps != NULL;
         if (lok) {
            D3D11_BLEND_DESC bdesc;
            memset(&bdesc, 0, sizeof(bdesc));
            bdesc.RenderTarget[0].BlendEnable = TRUE;
            bdesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
            bdesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
            bdesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
            bdesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
            bdesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
            bdesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
            bdesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            lok = SUCCEEDED(dev->lpVtbl->CreateBlendState(dev, &bdesc, &bs)) && bs != NULL;
            if (!lok) {
               step_fail("CreateBlendState (ONE,INV_SRC_ALPHA) failed");
            }
         }
         if (lok) {
            const unsigned char want4[4] = { 0x80, 0x80, 0x80, 0x80 };
            kit_bind(&k, k.vs_full, ps);
            ctx->lpVtbl->OMSetBlendState(ctx, bs, NULL, 0xFFFFFFFFu);
            ctx->lpVtbl->Draw(ctx, 3, 0);
            ctx->lpVtbl->OMSetBlendState(ctx, NULL, NULL, 0xFFFFFFFFu);
            lok = d2d_check_center(dev, ctx, k.rt, want4, "d2d_blend");
            if (!lok) {
               step_fail("premultiplied (ONE,INV_SRC_ALPHA) half-white not 0x80 gray");
            }
         }
         if (lok) {
            step_ok();
         }
         count(lok, "d2d_blend");
         if (bs) {
            bs->lpVtbl->Release(bs);
         }
         if (ps) {
            ps->lpVtbl->Release(ps);
         }
      }
      /* d2d_dualsrc：双输出 PS + (SRC1_ALPHA,INV_SRC1_ALPHA) → 128 灰 */
      step_begin("d2d_dualsrc");
      if (ks == 0) {
         printf("    no D3DCompile; SKIP\n");
         count_skip("d2d_dualsrc");
      } else {
         ID3D11PixelShader *ps = d2d_compile_ps(dev, HLSL_PS_DS, "ps_ds");
         ID3D11BlendState *bs = NULL;
         unsigned dok = ps != NULL;
         if (dok) {
            D3D11_BLEND_DESC bdesc;
            memset(&bdesc, 0, sizeof(bdesc));
            bdesc.RenderTarget[0].BlendEnable = TRUE;
            bdesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC1_ALPHA;
            bdesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC1_ALPHA;
            bdesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
            bdesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_SRC1_ALPHA;
            bdesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC1_ALPHA;
            bdesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
            bdesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
            if (FAILED(dev->lpVtbl->CreateBlendState(dev, &bdesc, &bs)) || !bs) {
               printf("    dual-source blend not accepted; SKIP\n");
               count_skip("d2d_dualsrc");
               dok = 2; /* 已 SKIP 标记 */
            }
         } else {
            count_skip("d2d_dualsrc");
            dok = 2;
         }
         if (dok == 1) {
            const unsigned char want4[4] = { 0x80, 0x80, 0x80, 0x80 };
            kit_bind(&k, k.vs_full, ps);
            ctx->lpVtbl->OMSetBlendState(ctx, bs, NULL, 0xFFFFFFFFu);
            ctx->lpVtbl->Draw(ctx, 3, 0);
            ctx->lpVtbl->OMSetBlendState(ctx, NULL, NULL, 0xFFFFFFFFu);
            dok = d2d_check_center(dev, ctx, k.rt, want4, "d2d_dualsrc");
            if (!dok) {
               step_fail("dual-source (SRC1_ALPHA,INV_SRC1_ALPHA) half not 0x80 gray");
            } else {
               step_ok();
            }
            count(dok, "d2d_dualsrc");
         }
         if (bs) {
            bs->lpVtbl->Release(bs);
         }
         if (ps) {
            ps->lpVtbl->Release(ps);
         }
      }
      /* d2d_int_attr：纯整数顶点格式交给 VS 的必须是整数位型。R16G16_SINT
       * 全屏三角 (-1,-1)/(3,-1)/(-1,3) + R32_SINT 实例值 0x80 → 中心 0x80 灰。驱动若把整数格式按
       * 浮点读（panfrost LD_ATTR.f32），坐标与实例值全错，中心不是 0x80。 */
      step_begin("d2d_int_attr");
      if (ks == 0) {
         printf("    no D3DCompile; SKIP\n");
         count_skip("d2d_int_attr");
      } else {
         static const D3D11_INPUT_ELEMENT_DESC ied[2] = {
            { "POSITION", 0, DXGI_FORMAT_R16G16_SINT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "TEXCOORD", 0, DXGI_FORMAT_R32_SINT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
         };
         static const short tri[6] = { -1, -1, 3, -1, -1, 3 };
         static const int ival[1] = { 0x80 };
         ID3DBlob *vcode = compile_hlsl(HLSL_VS_INT, "vs_int", "vs_4_0");
         ID3D11PixelShader *ps = d2d_compile_ps(dev, HLSL_PS_INT, "ps_int");
         ID3D11VertexShader *vs = NULL;
         ID3D11InputLayout *il = NULL;
         ID3D11Buffer *vb[2] = { NULL, NULL };
         unsigned iok = vcode != NULL && ps != NULL;
         if (iok) {
            D3D11_BUFFER_DESC bd;
            D3D11_SUBRESOURCE_DATA sd;
            const void *vc = vcode->lpVtbl->GetBufferPointer(vcode);
            SIZE_T vn = vcode->lpVtbl->GetBufferSize(vcode);
            memset(&bd, 0, sizeof(bd));
            memset(&sd, 0, sizeof(sd));
            iok = SUCCEEDED(dev->lpVtbl->CreateVertexShader(dev, vc, vn, NULL, &vs)) && vs != NULL &&
                  SUCCEEDED(dev->lpVtbl->CreateInputLayout(dev, ied, 2, vc, vn, &il)) && il != NULL;
            bd.Usage = D3D11_USAGE_IMMUTABLE;
            bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
            bd.ByteWidth = sizeof(tri);
            sd.pSysMem = tri;
            iok = iok && SUCCEEDED(dev->lpVtbl->CreateBuffer(dev, &bd, &sd, &vb[0])) && vb[0] != NULL;
            bd.ByteWidth = sizeof(ival);
            sd.pSysMem = ival;
            iok = iok && SUCCEEDED(dev->lpVtbl->CreateBuffer(dev, &bd, &sd, &vb[1])) && vb[1] != NULL;
            if (!iok) {
               step_fail("vs_int / input layout (R16G16_SINT + R32_SINT per-instance) / vertex buffers failed");
            }
         } else {
            step_fail("vs_int / ps_int compile or create failed");
         }
         if (iok) {
            const UINT strides[2] = { 4, 4 }, offs[2] = { 0, 0 };
            const unsigned char want4[4] = { 0x80, 0x80, 0x80, 0xFF };
            kit_bind(&k, vs, ps);
            ctx->lpVtbl->IASetInputLayout(ctx, il);
            ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 2, vb, strides, offs);
            ctx->lpVtbl->DrawInstanced(ctx, 3, 1, 0, 0);
            {
               ID3D11Buffer *nullvb[2] = { NULL, NULL };
               ctx->lpVtbl->IASetInputLayout(ctx, NULL);
               ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 2, nullvb, strides, offs);
            }
            iok = d2d_check_center(dev, ctx, k.rt, want4, "d2d_int_attr");
            if (!iok) {
               step_fail("integer vertex formats not delivered to the VS as integers");
            } else {
               step_ok();
            }
         }
         count(iok, "d2d_int_attr");
         if (vb[1]) {
            vb[1]->lpVtbl->Release(vb[1]);
         }
         if (vb[0]) {
            vb[0]->lpVtbl->Release(vb[0]);
         }
         if (il) {
            il->lpVtbl->Release(il);
         }
         if (vs) {
            vs->lpVtbl->Release(vs);
         }
         if (ps) {
            ps->lpVtbl->Release(ps);
         }
         if (vcode) {
            vcode->lpVtbl->Release(vcode);
         }
      }
      kit_free(&k);
   }

   /* ---- 真 D2D 七项（BGRA 设备；含粗体 / 斜体 / 表情与 WARP 比对） ---- */
   step_begin("d2dtext: d2d1/dwrite load");
   have_d2d = d2d_load(&d);
   if (have_d2d) {
      step_ok();
   }
   if (!have_d2d) {
      count_skip("d2d_gray");
      count_skip("d2d_clear");
      count_skip("d2d_icon");
      count_skip("d2d_bold");
      count_skip("d2d_italic");
      count_skip("d2d_emoji");
      count_skip("d2d_warpdiff");
   } else if (bdev == NULL) {
      step_fail("no BGRA device for D2D");
      count(0, "d2d_gray");
      count(0, "d2d_clear");
      count(0, "d2d_icon");
      count(0, "d2d_bold");
      count(0, "d2d_italic");
      count(0, "d2d_emoji");
      count(0, "d2d_warpdiff");
   } else {
      step_begin("d2dtext: d2d setup");
      if (!d2d_setup(&d, bdev)) {
         step_fail("D2D setup (device context / target / brush) failed");
         count(0, "d2d_gray");
         count(0, "d2d_clear");
         count(0, "d2d_icon");
         count(0, "d2d_bold");
         count(0, "d2d_italic");
         count(0, "d2d_emoji");
         count(0, "d2d_warpdiff");
      } else {
         step_ok();
         int ii;
         for (ii = 0; ii < 6; ii++) {
            const d2d_item_t *it = &d2d_items[ii];
            unsigned dirt = 0, colr = 0, n;
            if (g_swmod != NULL && ii == 5) {
               /* 软件档（-swdll → softpipe）无法运行彩色字形着色器：它用 temp 数组的
                * 间接寻址，softpipe 的 TGSI 解释器在 reg->Indirect.File ==
                * TGSI_FILE_ADDRESS 的断言上 abort。表情项留给开发板上的真 GPU；
                * warpdiff 的合成画面同样跳过该条带。 */
               printf("    d2d_emoji: SKIP on the software screen (-swdll): the color-font "
                      "shader aborts in softpipe's TGSI interpreter; judged on the board\n");
               count_skip("d2d_emoji");
               continue;
            }
            step_begin(it->name);
            n = d2d_draw_one(&d, bdev, bctx, it->aa, it->fam, it->size, it->weight, it->style,
                             it->opts, it->text, it->len, it->rect, &dirt, &colr);
            if (n == ~0u) {
               step_fail("draw / readback failed");
               count(0, it->name);
            } else {
               printf("\n    %s: text px=%u (need >= %u), colored px=%u (need >= %u), bg dirt=%u\n",
                      it->name, n, it->min_px, colr, it->min_col, dirt);
               if (n >= it->min_px && colr >= it->min_col && dirt == 0) {
                  step_ok();
               } else {
                  step_fail(n < it->min_px ? "too few text pixels"
                             : colr < it->min_col ? "glyphs came out monochrome"
                                                  : "background dirty");
               }
               count(n >= it->min_px && colr >= it->min_col && dirt == 0, it->name);
            }
         }

         /* 与 WARP 逐像素比对。同一套六条带画面（一次 BeginDraw 里逐条画，
          * 中间不 Clear）在本设备画一遍、D3D_DRIVER_TYPE_WARP 的 BGRA 设备再画一遍，读回
          * 逐像素逐分量比：差 > 2 的像素数不超过全图的 1/400 才 PASS；超限打印差异外接框与前
          * 8 个差异像素的两侧值。D2D 在同一运行时同一字体下渲染同一条命令流，两侧本应逐位相同。 */
         step_begin("d2d_warpdiff");
         {
            ID3D11Device *wdev = NULL;
            ID3D11DeviceContext *wctx = NULL;
            D3D_FEATURE_LEVEL wfl = 0;
            static const D3D_FEATURE_LEVEL wfls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                                      D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
            HRESULT whr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL,
                                            D3D11_CREATE_DEVICE_BGRA_SUPPORT, wfls, 4,
                                            D3D11_SDK_VERSION, &wdev, &wfl, &wctx);
            if (FAILED(whr) || !wdev || !wctx) {
               printf("\n    WARP reference device failed hr=0x%08lx (skip judged)\n",
                      (unsigned long)whr);
               step_fail("WARP reference device");
               count(0, "d2d_warpdiff");
            } else {
               d2d_t wd;
               int wsetup = d2d_load(&wd) && d2d_setup(&wd, wdev);
               if (!wsetup) {
                  d2d_free(&wd);
                  step_fail("D2D setup on the WARP reference device");
                  count(0, "d2d_warpdiff");
               } else {
                  unsigned char *mine = d2d_draw_scene(&d, bdev, bctx);
                  unsigned char *refs = d2d_draw_scene(&wd, wdev, wctx);
                  if (!mine || !refs) {
                     free(mine);
                     free(refs);
                     step_fail("scene draw / readback failed");
                     count(0, "d2d_warpdiff");
                  } else {
                     unsigned bad = 0, shown = 0, x, y;
                     unsigned minx = D2D_W, miny = D2D_H, maxx = 0, maxy = 0;
                     int worst = 0;
                     for (y = 0; y < D2D_H; y++) {
                        for (x = 0; x < D2D_W; x++) {
                           const unsigned char *a = mine + ((size_t)y * D2D_W + x) * 4;
                           const unsigned char *b = refs + ((size_t)y * D2D_W + x) * 4;
                           int dc, dmax = 0;
                           for (dc = 0; dc < 4; dc++) {
                              int dd = a[dc] > b[dc] ? a[dc] - b[dc] : b[dc] - a[dc];
                              if (dd > dmax) {
                                 dmax = dd;
                              }
                           }
                           if (dmax > (int)D2D_WARP_TOL) {
                              bad++;
                              if (dmax > worst) {
                                 worst = dmax;
                              }
                              if (x < minx) minx = x;
                              if (x > maxx) maxx = x;
                              if (y < miny) miny = y;
                              if (y > maxy) maxy = y;
                              if (shown < 8) {
                                 printf("\n      px(%u,%u) this=(%u,%u,%u,%u) warp=(%u,%u,%u,%u)",
                                        x, y, a[2], a[1], a[0], a[3], b[2], b[1], b[0], b[3]);
                                 shown++;
                              }
                           }
                        }
                     }
                     free(mine);
                     free(refs);
                     printf("\n    d2d_warpdiff: bad px=%u (tolerate <= %u), worst channel "
                            "diff=%u, diff box=%s\n",
                            bad, D2D_WARP_MAX_PX, worst,
                            bad ? "see above pixels / box follows" : "n/a");
                     if (bad) {
                        printf("\n    diff bbox: (%u,%u)-(%u,%u)\n", minx, miny, maxx, maxy);
                     }
                     if (bad <= D2D_WARP_MAX_PX) {
                        step_ok();
                     } else {
                        step_fail("more pixels differ from WARP than tolerated");
                     }
                     count(bad <= D2D_WARP_MAX_PX, "d2d_warpdiff");
                  }
                  d2d_free(&wd);
               }
               wctx->lpVtbl->Release(wctx);
               wdev->lpVtbl->Release(wdev);
            }
         }
      }
   }
   d2d_free(&d);
   if (bctx) {
      bctx->lpVtbl->Release(bctx);
   }
   if (bdev) {
      bdev->lpVtbl->Release(bdev);
   }
}

/* ---- -fl101：特性级别 10_1 的能力判据 + -swdll 软件档 ---------------------------------------------------------------
 * FL 10_1 相对 10_0 多出来的能力 ：
 * shader model 4.1（gather4 / lod / samplepos / sampleinfo / SV_SampleIndex / oMask）、立方体数组、逐 RT 混合、
 * 4x MSAA、深度 MSAA 纹理当 SRV 读。 */

/* -swdll 时设备建在软件 UMD 上（适配器参数不用），否则建在选中适配器上 */
static HRESULT
probe_create_device(IDXGIAdapter1 *ad, UINT flags, const D3D_FEATURE_LEVEL *fls, UINT nfl, ID3D11Device **dev,
                    D3D_FEATURE_LEVEL *got, ID3D11DeviceContext **ctx)
{
   if (g_swmod != NULL) {
      return D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_SOFTWARE, g_swmod, flags, fls, nfl, D3D11_SDK_VERSION, dev, got,
                               ctx);
   }
   return D3D11CreateDevice((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, flags, fls, nfl, D3D11_SDK_VERSION, dev,
                            got, ctx);
}

#define HLSL_VS_Z HLSL_VO                                                                                            \
   "VO vs_z(uint id : SV_VertexID) { VO o; float2 v = float2(id == 1 ? 3.0f : -1.0f, id == 2 ? 3.0f : -1.0f);\n" \
   "  o.p = float4(v, 0.25f, 1.0f); o.uv = float2(v.x * 0.5f + 0.5f, 0.5f - v.y * 0.5f); return o; }\n"
#define HLSL_FL_MRT "struct PO { float4 c0 : SV_Target0; float4 c1 : SV_Target1; };\n"                               \
   "PO ps_mrt(float4 p : SV_Position) { PO o; o.c0 = float4(64.0f, 128.0f, 0.0f, 255.0f) / 255.0f;\n"           \
   "  o.c1 = float4(128.0f, 255.0f, 0.0f, 255.0f) / 255.0f; return o; }\n"
#define HLSL_FL_CUBEARRAY "TextureCubeArray<float4> tca : register(t0); SamplerState s0 : register(s0);\n"            \
   "float4 ps_ca(float4 p : SV_Position) : SV_Target { uint k = (uint)p.x / 4u; uint f = k % 6u;\n"               \
   "  float3 d = f == 0u ? float3(1, 0, 0) : f == 1u ? float3(-1, 0, 0) : f == 2u ? float3(0, 1, 0) :\n"           \
   "             f == 3u ? float3(0, -1, 0) : f == 4u ? float3(0, 0, 1) : float3(0, 0, -1);\n"                       \
   "  return tca.SampleLevel(s0, float4(d, (float)(k / 6u)), 0.0f); }\n"
#define HLSL_FL_GATHER "Texture2D<float4> t0 : register(t0); SamplerState s0 : register(s0);\n"                       \
   "float4 ps_g4(float4 p : SV_Position) : SV_Target {\n"                                                           \
   "  if (p.x < 1.0f) return t0.Gather(s0, float2(0.5f, 0.5f));\n"                                                  \
   "  return t0.Gather(s0, float2(0.5f, 0.5f), int2(1, 0)); }\n"
#define HLSL_FL_LOD "Texture2D<float4> t0 : register(t0); SamplerState s0 : register(s0);\n" HLSL_VO                   \
   "float4 ps_lod(VO i) : SV_Target { float a = t0.CalculateLevelOfDetail(s0, i.uv);\n"                             \
   "  float b = t0.CalculateLevelOfDetailUnclamped(s0, i.uv); return float4(a / 8.0f, b / 8.0f, 0.0f, 1.0f); }\n"
#define HLSL_FL_MSDEPTH "Texture2DMS<float> td : register(t0);\n"                                                     \
   "float4 ps_msd(float4 p : SV_Position) : SV_Target { int2 c = int2(p.xy);\n"                                     \
   "  return float4(td.Load(c, 0), td.Load(c, 1), td.Load(c, 2), td.Load(c, 3)); }\n"
#define HLSL_FL_SINFO "Texture2DMS<float4> tm : register(t0);\n"                                                      \
   "float4 ps_si(float4 p : SV_Position) : SV_Target { uint w, h, n; tm.GetDimensions(w, h, n);\n"                   \
   "  float2 sp = tm.GetSamplePosition((uint)p.x);\n"                                                               \
   "  return float4((float)n / 16.0f, sp.x + 0.5f, sp.y + 0.5f, (float)w / 16.0f); }\n"
#define HLSL_FL_RSINFO                                                                                               \
   "float4 ps_rs(float4 p : SV_Position) : SV_Target { uint n = GetRenderTargetSampleCount();\n"                    \
   "  float2 sp = GetRenderTargetSamplePosition((uint)p.x);\n"                                                      \
   "  return float4((float)n / 16.0f, sp.x + 0.5f, sp.y + 0.5f, 1.0f); }\n"

/* D3D11_STANDARD_MULTISAMPLE_PATTERN 4x 的采样位置（1/16 像素，相对像素中心） */
static const int fl_std4[4][2] = { { -2, -6 }, { 6, -2 }, { -6, 2 }, { 2, 6 } };
/* D3D11_STANDARD_MULTISAMPLE_PATTERN 16x 的采样位置（同一单位），与 panfrost 的 D3D 16x 栅格同表
 * （mesa 的 src/panfrost/lib/pan_samples.c 里 MALI_SAMPLE_PATTERN_D3D_16X_GRID 一项） */
static const int fl_std16[16][2] = { { 1, 1 },   { -1, -3 }, { -3, 2 }, { 4, -1 },  { -5, -2 }, { 2, 5 },
                                     { 5, 3 },   { 3, -5 },  { -2, 6 }, { 0, -7 },  { -4, -6 }, { -6, 4 },
                                     { -8, 0 },  { 7, -4 },  { 6, 7 },  { -7, -8 } };

typedef struct {
   ID3D11Device *dev;
   ID3D11DeviceContext *ctx;
   ID3D11VertexShader *vs_full, *vs_z;
   ID3D11RasterizerState *rs;
   ID3D11SamplerState *samp_point, *samp_linear;
   int msaa4;        /* R8G8B8A8_UNORM 的 4x 档数 > 0 */
   int have_vs;      /* 1 = 两个 VS 都好；0 = 没编译器（着色器项 SKIP）；-1 = Create*Shader 失败 */
} flkit_t;

typedef struct {
   ID3D11Texture2D *tex;
   ID3D11RenderTargetView *rtv;
} fl_rt_t;

#define FL_REL(o) do { if ((o) != NULL) { (o)->lpVtbl->Release(o); (o) = NULL; } } while (0)

/* w×h R8G8B8A8_UNORM 渲染目标（samples > 1 用标准样式）；RTV 用缺省描述（2D / 2DMS 随资源） */
static int
fl_rt(ID3D11Device *dev, unsigned w, unsigned h, unsigned samples, fl_rt_t *rt)
{
   D3D11_TEXTURE2D_DESC td;
   memset(rt, 0, sizeof(*rt));
   memset(&td, 0, sizeof(td));
   td.Width = w;
   td.Height = h;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = samples;
   td.SampleDesc.Quality = samples > 1 ? (UINT)D3D11_STANDARD_MULTISAMPLE_PATTERN : 0;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   HRESULT hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &rt->tex);
   if (SUCCEEDED(hr) && rt->tex != NULL) {
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)rt->tex, NULL, &rt->rtv);
   }
   if (FAILED(hr) || rt->rtv == NULL) {
      printf("\n    FL101 render target %ux%u x%u: hr=0x%08lx", w, h, samples, (unsigned long)hr);
      FL_REL(rt->rtv);
      FL_REL(rt->tex);
      return 0;
   }
   return 1;
}

static void
fl_rt_free(fl_rt_t *rt)
{
   FL_REL(rt->rtv);
   FL_REL(rt->tex);
}

/* 1 = 好；0 = 没编译器 / 编译失败（SKIP，原因 compile_hlsl 已打）；-1 = CreatePixelShader 失败（被测对象的错） */
static int
fl_ps(ID3D11Device *dev, const char *src, const char *entry, ID3D11PixelShader **ps)
{
   *ps = NULL;
   ID3DBlob *b = compile_hlsl(src, entry, "ps_4_1");
   if (b == NULL) {
      return 0;
   }
   HRESULT hr = dev->lpVtbl->CreatePixelShader(dev, b->lpVtbl->GetBufferPointer(b), b->lpVtbl->GetBufferSize(b), NULL,
                                               ps);
   b->lpVtbl->Release(b);
   if (FAILED(hr) || *ps == NULL) {
      printf("\n    FL101 CreatePixelShader(%s, ps_4_1) failed: hr=0x%08lx", entry, (unsigned long)hr);
      return -1;
   }
   return 1;
}

static int
fl_vs(ID3D11Device *dev, const char *src, const char *entry, ID3D11VertexShader **vs)
{
   *vs = NULL;
   ID3DBlob *b = compile_hlsl(src, entry, "vs_4_1");
   if (b == NULL) {
      return 0;
   }
   HRESULT hr = dev->lpVtbl->CreateVertexShader(dev, b->lpVtbl->GetBufferPointer(b), b->lpVtbl->GetBufferSize(b), NULL,
                                                vs);
   b->lpVtbl->Release(b);
   if (FAILED(hr) || *vs == NULL) {
      printf("\n    FL101 CreateVertexShader(%s, vs_4_1) failed: hr=0x%08lx", entry, (unsigned long)hr);
      return -1;
   }
   return 1;
}

/* 全屏三角画到 nrt 个 RT（+ 可选 DSV），视口 vw×vh；输入装配走 SV_VertexID */
static void
fl_draw(flkit_t *k, ID3D11VertexShader *vs, ID3D11PixelShader *ps, UINT nrt, ID3D11RenderTargetView *const *rtvs,
        ID3D11DepthStencilView *dsv, float vw, float vh)
{
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, vw, vh, 0.0f, 1.0f };
   ID3D11DeviceContext *ctx = k->ctx;
   ctx->lpVtbl->OMSetRenderTargets(ctx, nrt, rtvs, dsv);
   ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
   ctx->lpVtbl->RSSetState(ctx, k->rs);
   ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   ctx->lpVtbl->IASetInputLayout(ctx, NULL);
   ctx->lpVtbl->VSSetShader(ctx, vs, NULL, 0);
   ctx->lpVtbl->PSSetShader(ctx, ps, NULL, 0);
   ctx->lpVtbl->Draw(ctx, 3, 0);
}

/* 一个像素（R,G,B,A 内存序）各通道差 ≤ tol；不符打一行 got / want */
static int
fl_px(const char *item, const unsigned char *img, unsigned w, unsigned x, unsigned y, const unsigned char want[4],
      int tol)
{
   const unsigned char *g = img + ((size_t)y * w + x) * 4;
   for (int ch = 0; ch < 4; ch++) {
      int d = (int)g[ch] - (int)want[ch];
      if (d < -tol || d > tol) {
         printf("\n    FL101 %s: px(%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u (tol %d)", item, x, y, g[0], g[1], g[2],
                g[3], want[0], want[1], want[2], want[3], tol);
         return 0;
      }
   }
   return 1;
}

/* 着色器项的公共收尾：shader_rc 0 = SKIP；否则按 ok 计 */
static void
fl_count(int shader_rc, int ok, const char *name)
{
   if (shader_rc == 0) {
      printf("    (shader compiler unavailable)\n");
      count_skip(name);
      return;
   }
   if (ok) {
      step_ok();
   } else {
      step_fail("criterion not met (details above)");
   }
   count(ok, name);
}

/* fl101_msaa_caps */
static void
test_fl101_msaa_caps(flkit_t *k)
{
   static const struct {
      DXGI_FORMAT f;
      const char *n;
   } fmts[] = {
      { DXGI_FORMAT_R8G8B8A8_UNORM, "R8G8B8A8_UNORM" },         { DXGI_FORMAT_B8G8R8A8_UNORM, "B8G8R8A8_UNORM" },
      { DXGI_FORMAT_R16G16B16A16_FLOAT, "R16G16B16A16_FLOAT" }, { DXGI_FORMAT_R10G10B10A2_UNORM, "R10G10B10A2_UNORM" },
      { DXGI_FORMAT_R32_FLOAT, "R32_FLOAT" },                   { DXGI_FORMAT_D24_UNORM_S8_UINT, "D24_UNORM_S8_UINT" },
      { DXGI_FORMAT_D32_FLOAT, "D32_FLOAT" },                   { DXGI_FORMAT_D16_UNORM, "D16_UNORM" },
   };
   step_begin("fl101_msaa_caps");
   printf("\n");
   int ok = 1;
   for (unsigned i = 0; i < sizeof(fmts) / sizeof(fmts[0]); i++) {
      UINT q4 = 0, q8 = 0, sup = 0;
      k->dev->lpVtbl->CheckMultisampleQualityLevels(k->dev, fmts[i].f, 4, &q4);
      k->dev->lpVtbl->CheckMultisampleQualityLevels(k->dev, fmts[i].f, 8, &q8);
      k->dev->lpVtbl->CheckFormatSupport(k->dev, fmts[i].f, &sup);
      printf("    FL101-MSAA %-18s q4=%u q8=%u ms_rt=%u ms_load=%u ms_resolve=%u\n", fmts[i].n, q4, q8,
             (sup & D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET) ? 1u : 0u,
             (sup & D3D11_FORMAT_SUPPORT_MULTISAMPLE_LOAD) ? 1u : 0u,
             (sup & D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE) ? 1u : 0u);
      if (q4 == 0) {
         ok = 0;
      }
   }
   if (!ok && g_swmod != NULL && !k->msaa4) {
      printf("    FL101-MSAA -swdll: the software screen (softpipe) has no MSAA\n");
      count_skip("fl101_msaa_caps");
      return;
   }
   fl_count(1, ok, "fl101_msaa_caps");
}

/* fl101_indep_blend：RT0 (ONE,ONE) ADD，RT1 (DEST_COLOR,ZERO) ADD，alpha 两个都 (ONE,ZERO)；两张都先清 64 */
static void
test_fl101_indep_blend(flkit_t *k)
{
   step_begin("fl101_indep_blend");
   ID3D11PixelShader *ps = NULL;
   ID3D11BlendState *bs = NULL;
   fl_rt_t rt[2];
   memset(rt, 0, sizeof(rt));
   int rc = k->have_vs > 0 ? fl_ps(k->dev, HLSL_FL_MRT, "ps_mrt", &ps) : k->have_vs;
   int ok = rc > 0 && fl_rt(k->dev, 16, 16, 1, &rt[0]) && fl_rt(k->dev, 16, 16, 1, &rt[1]);
   if (ok) {
      D3D11_BLEND_DESC bd;
      memset(&bd, 0, sizeof(bd));
      bd.IndependentBlendEnable = TRUE;
      for (int i = 0; i < 2; i++) {
         D3D11_RENDER_TARGET_BLEND_DESC *t = &bd.RenderTarget[i];
         t->BlendEnable = TRUE;
         t->SrcBlend = i == 0 ? D3D11_BLEND_ONE : D3D11_BLEND_DEST_COLOR;
         t->DestBlend = i == 0 ? D3D11_BLEND_ONE : D3D11_BLEND_ZERO;
         t->BlendOp = D3D11_BLEND_OP_ADD;
         t->SrcBlendAlpha = D3D11_BLEND_ONE;
         t->DestBlendAlpha = D3D11_BLEND_ZERO;
         t->BlendOpAlpha = D3D11_BLEND_OP_ADD;
         t->RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
      }
      HRESULT hr = k->dev->lpVtbl->CreateBlendState(k->dev, &bd, &bs);
      if (FAILED(hr) || bs == NULL) {
         printf("\n    FL101 CreateBlendState(IndependentBlendEnable) failed: hr=0x%08lx", (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      const float c64[4] = { 64.0f / 255.0f, 64.0f / 255.0f, 64.0f / 255.0f, 1.0f };
      ID3D11RenderTargetView *rtvs[2] = { rt[0].rtv, rt[1].rtv };
      k->ctx->lpVtbl->ClearRenderTargetView(k->ctx, rt[0].rtv, c64);
      k->ctx->lpVtbl->ClearRenderTargetView(k->ctx, rt[1].rtv, c64);
      k->ctx->lpVtbl->OMSetBlendState(k->ctx, bs, NULL, 0xffffffff);
      fl_draw(k, k->vs_full, ps, 2, rtvs, NULL, 16.0f, 16.0f);
      k->ctx->lpVtbl->OMSetBlendState(k->ctx, NULL, NULL, 0xffffffff);
      static const unsigned char want[2][4] = { { 128, 192, 64, 255 }, { 32, 64, 0, 255 } };
      for (int i = 0; i < 2 && ok; i++) {
         unsigned w = 0, h = 0;
         unsigned char *img = snap_rgba(k->dev, k->ctx, rt[i].tex, &w, &h);
         if (img == NULL) {
            ok = 0;
            break;
         }
         for (unsigned y = 0; y < h && ok; y++) {
            for (unsigned x = 0; x < w && ok; x++) {
               ok = fl_px(i == 0 ? "fl101_indep_blend rt0" : "fl101_indep_blend rt1", img, w, x, y, want[i], 2);
            }
         }
         if (ok) {
            printf("\n    FL101 indep_blend rt%d: all 16x16 = %u,%u,%u,%u", i, want[i][0], want[i][1], want[i][2],
                   want[i][3]);
         }
         free(img);
      }
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "fl101_indep_blend");
   fl_rt_free(&rt[1]);
   fl_rt_free(&rt[0]);
   FL_REL(bs);
   FL_REL(ps);
}

/* 第 k 面（0..11）的颜色：立方体 k/6 的第 k%6 面 */
static void
fl_face_color(unsigned k, unsigned char c[4])
{
   c[0] = (unsigned char)(20 * k + 10);
   c[1] = (unsigned char)(250 - 20 * k);
   c[2] = (unsigned char)(7 * k);
   c[3] = 255;
}

/* fl101_cube_array */
static void
test_fl101_cube_array(flkit_t *k)
{
   step_begin("fl101_cube_array");
   ID3D11PixelShader *ps = NULL;
   ID3D11Texture2D *tex = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   fl_rt_t rt;
   memset(&rt, 0, sizeof(rt));
   int rc = k->have_vs > 0 ? fl_ps(k->dev, HLSL_FL_CUBEARRAY, "ps_ca", &ps) : k->have_vs;
   int ok = rc > 0 && fl_rt(k->dev, 48, 4, 1, &rt);
   if (ok) {
      static unsigned char faces[12][4 * 4 * 4];
      D3D11_SUBRESOURCE_DATA init[12];
      for (unsigned f = 0; f < 12; f++) {
         unsigned char c[4];
         fl_face_color(f, c);
         for (unsigned t = 0; t < 16; t++) {
            memcpy(&faces[f][t * 4], c, 4);
         }
         init[f].pSysMem = faces[f];
         init[f].SysMemPitch = 16;
         init[f].SysMemSlicePitch = 0;
      }
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = 4;
      td.Height = 4;
      td.MipLevels = 1;
      td.ArraySize = 12;
      td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      td.MiscFlags = D3D11_RESOURCE_MISC_TEXTURECUBE;
      HRESULT hr = k->dev->lpVtbl->CreateTexture2D(k->dev, &td, init, &tex);
      if (SUCCEEDED(hr) && tex != NULL) {
         D3D11_SHADER_RESOURCE_VIEW_DESC sv;
         memset(&sv, 0, sizeof(sv));
         sv.Format = td.Format;
         sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURECUBEARRAY;
         sv.TextureCubeArray.MostDetailedMip = 0;
         sv.TextureCubeArray.MipLevels = 1;
         sv.TextureCubeArray.First2DArrayFace = 0;
         sv.TextureCubeArray.NumCubes = 2;
         hr = k->dev->lpVtbl->CreateShaderResourceView(k->dev, (ID3D11Resource *)tex, &sv, &srv);
      }
      if (FAILED(hr) || srv == NULL) {
         printf("\n    FL101 cube array texture / SRV(TEXTURECUBEARRAY, 2 cubes) failed: hr=0x%08lx",
                (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      k->ctx->lpVtbl->ClearRenderTargetView(k->ctx, rt.rtv, black);
      k->ctx->lpVtbl->PSSetShaderResources(k->ctx, 0, 1, &srv);
      k->ctx->lpVtbl->PSSetSamplers(k->ctx, 0, 1, &k->samp_point);
      fl_draw(k, k->vs_full, ps, 1, &rt.rtv, NULL, 48.0f, 4.0f);
      ID3D11ShaderResourceView *none = NULL;
      k->ctx->lpVtbl->PSSetShaderResources(k->ctx, 0, 1, &none);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(k->dev, k->ctx, rt.tex, &w, &h);
      ok = img != NULL;
      for (unsigned f = 0; f < 12 && ok; f++) {
         unsigned char want[4];
         fl_face_color(f, want);
         ok = fl_px("fl101_cube_array", img, w, f * 4 + 2, 2, want, 1);
         if (!ok) {
            printf(" (cube %u face %u)", f / 6, f % 6);
         }
      }
      if (ok) {
         printf("\n    FL101 cube_array: 2 cubes x 6 faces all sampled right");
      }
      free(img);
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "fl101_cube_array");
   fl_rt_free(&rt);
   FL_REL(srv);
   FL_REL(tex);
   FL_REL(ps);
}

/* gather 纹理 (i,j) 的 red */
static unsigned char
fl_g4_red(unsigned i, unsigned j)
{
   return (unsigned char)(10 + 16 * i + 64 * j);
}

/* fl101_gather4：Gather 在 uv (0.5,0.5)（纹素 1..2 × 1..2 的公共角）：x=(i0,j1) y=(i1,j1) z=(i1,j0) w=(i0,j0)
 * ；第二个像素带 int2(1,0) 偏移 */
static void
test_fl101_gather4(flkit_t *k)
{
   step_begin("fl101_gather4");
   ID3D11PixelShader *ps = NULL;
   ID3D11Texture2D *tex = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   fl_rt_t rt;
   memset(&rt, 0, sizeof(rt));
   int rc = k->have_vs > 0 ? fl_ps(k->dev, HLSL_FL_GATHER, "ps_g4", &ps) : k->have_vs;
   int ok = rc > 0 && fl_rt(k->dev, 2, 1, 1, &rt);
   if (ok) {
      unsigned char px[4 * 4 * 4];
      for (unsigned j = 0; j < 4; j++) {
         for (unsigned i = 0; i < 4; i++) {
            unsigned char *p = &px[(j * 4 + i) * 4];
            p[0] = fl_g4_red(i, j);
            p[1] = 0;
            p[2] = 0;
            p[3] = 255;
         }
      }
      D3D11_SUBRESOURCE_DATA init = { px, 16, 0 };
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = 4;
      td.Height = 4;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      HRESULT hr = k->dev->lpVtbl->CreateTexture2D(k->dev, &td, &init, &tex);
      if (SUCCEEDED(hr) && tex != NULL) {
         hr = k->dev->lpVtbl->CreateShaderResourceView(k->dev, (ID3D11Resource *)tex, NULL, &srv);
      }
      if (FAILED(hr) || srv == NULL) {
         printf("\n    FL101 gather texture / SRV failed: hr=0x%08lx", (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      k->ctx->lpVtbl->PSSetShaderResources(k->ctx, 0, 1, &srv);
      k->ctx->lpVtbl->PSSetSamplers(k->ctx, 0, 1, &k->samp_point);
      fl_draw(k, k->vs_full, ps, 1, &rt.rtv, NULL, 2.0f, 1.0f);
      ID3D11ShaderResourceView *none = NULL;
      k->ctx->lpVtbl->PSSetShaderResources(k->ctx, 0, 1, &none);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(k->dev, k->ctx, rt.tex, &w, &h);
      ok = img != NULL;
      for (unsigned o = 0; o < 2 && ok; o++) {
         unsigned i0 = 1 + o, i1 = 2 + o, j0 = 1, j1 = 2;
         const unsigned char want[4] = { fl_g4_red(i0, j1), fl_g4_red(i1, j1), fl_g4_red(i1, j0), fl_g4_red(i0, j0) };
         ok = fl_px(o == 0 ? "fl101_gather4" : "fl101_gather4 offset(1,0)", img, w, o, 0, want, 1);
         if (ok) {
            printf("\n    FL101 gather4%s = %u,%u,%u,%u", o ? " offset(1,0)" : "", want[0], want[1], want[2], want[3]);
         }
      }
      free(img);
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "fl101_gather4");
   fl_rt_free(&rt);
   FL_REL(srv);
   FL_REL(tex);
   FL_REL(ps);
}

/* fl101_lod：64x64 七级 mip 画到 16x16（uv 0..1 铺满）：每像素 4 纹素 → LOD 2.0；输出 lod / 8 */
static void
test_fl101_lod(flkit_t *k)
{
   step_begin("fl101_lod");
   ID3D11PixelShader *ps = NULL;
   ID3D11Texture2D *tex = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   fl_rt_t rt;
   memset(&rt, 0, sizeof(rt));
   int rc = k->have_vs > 0 ? fl_ps(k->dev, HLSL_FL_LOD, "ps_lod", &ps) : k->have_vs;
   int ok = rc > 0 && fl_rt(k->dev, 16, 16, 1, &rt);
   if (ok) {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = 64;
      td.Height = 64;
      td.MipLevels = 7;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      HRESULT hr = k->dev->lpVtbl->CreateTexture2D(k->dev, &td, NULL, &tex);
      if (SUCCEEDED(hr) && tex != NULL) {
         hr = k->dev->lpVtbl->CreateShaderResourceView(k->dev, (ID3D11Resource *)tex, NULL, &srv);
      }
      if (FAILED(hr) || srv == NULL) {
         printf("\n    FL101 lod texture / SRV failed: hr=0x%08lx", (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      k->ctx->lpVtbl->PSSetShaderResources(k->ctx, 0, 1, &srv);
      k->ctx->lpVtbl->PSSetSamplers(k->ctx, 0, 1, &k->samp_linear);
      fl_draw(k, k->vs_full, ps, 1, &rt.rtv, NULL, 16.0f, 16.0f);
      ID3D11ShaderResourceView *none = NULL;
      k->ctx->lpVtbl->PSSetShaderResources(k->ctx, 0, 1, &none);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(k->dev, k->ctx, rt.tex, &w, &h);
      ok = img != NULL;
      if (ok) {
         const unsigned char want[4] = { 64, 64, 0, 255 }; /* 2.0 / 8 * 255 = 63.75 */
         ok = fl_px("fl101_lod", img, w, 8, 8, want, 3) && fl_px("fl101_lod", img, w, 3, 12, want, 3);
         const unsigned char *g = img + (8 * w + 8) * 4;
         printf("\n    FL101 lod clamped=%.3f unclamped=%.3f (want 2.000)", g[0] * 8.0 / 255.0, g[1] * 8.0 / 255.0);
      }
      free(img);
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "fl101_lod");
   fl_rt_free(&rt);
   FL_REL(srv);
   FL_REL(tex);
   FL_REL(ps);
}

/* MSAA 项在 -swdll（softpipe 没有 MSAA）下的跳过口径；返回 1 = 已记 SKIP */
static int
fl_msaa_skip(flkit_t *k, const char *name)
{
   if (g_swmod != NULL && !k->msaa4) {
      printf("    FL101 %s: -swdll software screen has no 4x MSAA\n", name);
      count_skip(name);
      return 1;
   }
   return 0;
}

/* fl101_ms_depth：4x 深度纹理清 0.75、左半（视口 8 宽）画 z=0.25（LESS），再逐采样 Load */
static void
test_fl101_ms_depth(flkit_t *k)
{
   step_begin("fl101_ms_depth");
   if (fl_msaa_skip(k, "fl101_ms_depth")) {
      return;
   }
   ID3D11PixelShader *ps = NULL;
   ID3D11Texture2D *tex = NULL;
   ID3D11DepthStencilView *dsv = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   ID3D11DepthStencilState *dss = NULL;
   fl_rt_t rt;
   memset(&rt, 0, sizeof(rt));
   int rc = k->have_vs > 0 ? fl_ps(k->dev, HLSL_FL_MSDEPTH, "ps_msd", &ps) : k->have_vs;
   int ok = rc > 0 && fl_rt(k->dev, 16, 16, 1, &rt);
   if (ok) {
      const char *what = "CreateTexture2D(R32_TYPELESS 4x DS|SRV)";
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = 16;
      td.Height = 16;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_R32_TYPELESS;
      td.SampleDesc.Count = 4;
      td.SampleDesc.Quality = (UINT)D3D11_STANDARD_MULTISAMPLE_PATTERN;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
      HRESULT hr = k->dev->lpVtbl->CreateTexture2D(k->dev, &td, NULL, &tex);
      if (SUCCEEDED(hr)) {
         D3D11_DEPTH_STENCIL_VIEW_DESC dv;
         memset(&dv, 0, sizeof(dv));
         dv.Format = DXGI_FORMAT_D32_FLOAT;
         dv.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DMS;
         what = "CreateDepthStencilView(D32_FLOAT, 2DMS)";
         hr = k->dev->lpVtbl->CreateDepthStencilView(k->dev, (ID3D11Resource *)tex, &dv, &dsv);
      }
      if (SUCCEEDED(hr)) {
         D3D11_SHADER_RESOURCE_VIEW_DESC sv;
         memset(&sv, 0, sizeof(sv));
         sv.Format = DXGI_FORMAT_R32_FLOAT;
         sv.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
         what = "CreateShaderResourceView(R32_FLOAT, 2DMS) of the depth texture";
         hr = k->dev->lpVtbl->CreateShaderResourceView(k->dev, (ID3D11Resource *)tex, &sv, &srv);
      }
      if (SUCCEEDED(hr)) {
         D3D11_DEPTH_STENCIL_DESC dd;
         memset(&dd, 0, sizeof(dd));
         dd.DepthEnable = TRUE;
         dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
         dd.DepthFunc = D3D11_COMPARISON_LESS;
         what = "CreateDepthStencilState";
         hr = k->dev->lpVtbl->CreateDepthStencilState(k->dev, &dd, &dss);
      }
      if (FAILED(hr) || dss == NULL) {
         printf("\n    FL101 %s failed: hr=0x%08lx", what, (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      ID3D11DeviceContext *ctx = k->ctx;
      ctx->lpVtbl->ClearDepthStencilView(ctx, dsv, D3D11_CLEAR_DEPTH, 0.75f, 0);
      ctx->lpVtbl->OMSetDepthStencilState(ctx, dss, 0);
      fl_draw(k, k->vs_z, NULL, 0, NULL, dsv, 8.0f, 16.0f);
      ctx->lpVtbl->OMSetDepthStencilState(ctx, NULL, 0);
      ctx->lpVtbl->OMSetRenderTargets(ctx, 0, NULL, NULL); /* DSV 解绑后才能当 SRV 读 */
      ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, &srv);
      fl_draw(k, k->vs_full, ps, 1, &rt.rtv, NULL, 16.0f, 16.0f);
      ID3D11ShaderResourceView *none = NULL;
      ctx->lpVtbl->PSSetShaderResources(ctx, 0, 1, &none);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(k->dev, ctx, rt.tex, &w, &h);
      ok = img != NULL;
      static const unsigned char near_[4] = { 64, 64, 64, 64 }, far_[4] = { 191, 191, 191, 191 };
      for (unsigned y = 0; y < h && ok; y++) {
         for (unsigned x = 0; x < w && ok; x++) {
            ok = fl_px("fl101_ms_depth", img, w, x, y, x < 8 ? near_ : far_, 2);
         }
      }
      if (ok) {
         printf("\n    FL101 ms_depth: 4 samples/px read back, left = 0.25, right = 0.75");
      }
      free(img);
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "fl101_ms_depth");
   fl_rt_free(&rt);
   FL_REL(dss);
   FL_REL(srv);
   FL_REL(dsv);
   FL_REL(tex);
   FL_REL(ps);
}

/* n 采样（4 或 16）标准样式第 i 个采样的期望值：(采样数 n / 16, x + 0.5, y + 0.5, a) */
static void
fl_pos_want(unsigned n, unsigned i, unsigned char a, unsigned char want[4])
{
   const int *p = n == 16u ? fl_std16[i] : fl_std4[i];
   want[0] = (unsigned char)(n / 16.0 * 255.0 + 0.5); /* 4x：63.75 → 64；16x：255 */
   want[1] = (unsigned char)((p[0] + 8) / 16.0 * 255.0 + 0.5);
   want[2] = (unsigned char)((p[1] + 8) / 16.0 * 255.0 + 0.5);
   want[3] = a;
}

/* -ms16 的两项先查 R8G8B8A8_UNORM 在 16x 下的档数：前端按公式报可用，0 档说明没报，判 FAIL 并写出读数 */
static int
fl_ms16_missing(flkit_t *k, const char *name)
{
   UINT q16 = 0;
   HRESULT hr = k->dev->lpVtbl->CheckMultisampleQualityLevels(k->dev, DXGI_FORMAT_R8G8B8A8_UNORM, 16, &q16);
   printf("\n    FL101 %s: 16x MSAA levels (R8G8B8A8_UNORM) = %u, hr=0x%08lx", name, q16, (unsigned long)hr);
   return q16 == 0;
}

/* fl101_sampleinfo（-ms16 时另有 fl101_sampleinfo16）：n 采样纹理 GetDimensions 的采样数 + GetSamplePosition(像素 x) */
static void
test_fl101_sampleinfo_n(flkit_t *k, unsigned n, const char *name)
{
   step_begin(name);
   if (fl_msaa_skip(k, name)) {
      return;
   }
   if (n == 16u && fl_ms16_missing(k, name)) {
      printf("\n");
      fl_count(1, 0, name);
      return;
   }
   ID3D11PixelShader *ps = NULL;
   ID3D11Texture2D *tex = NULL;
   ID3D11ShaderResourceView *srv = NULL;
   fl_rt_t rt;
   memset(&rt, 0, sizeof(rt));
   int rc = k->have_vs > 0 ? fl_ps(k->dev, HLSL_FL_SINFO, "ps_si", &ps) : k->have_vs;
   int ok = rc > 0 && fl_rt(k->dev, n, 1, 1, &rt);
   if (ok) {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = n;
      td.Height = 4;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      td.SampleDesc.Count = n;
      td.SampleDesc.Quality = (UINT)D3D11_STANDARD_MULTISAMPLE_PATTERN;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
      HRESULT hr = k->dev->lpVtbl->CreateTexture2D(k->dev, &td, NULL, &tex);
      if (SUCCEEDED(hr) && tex != NULL) {
         hr = k->dev->lpVtbl->CreateShaderResourceView(k->dev, (ID3D11Resource *)tex, NULL, &srv);
      }
      if (FAILED(hr) || srv == NULL) {
         printf("\n    FL101 %ux texture / SRV(2DMS) failed: hr=0x%08lx", n, (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      k->ctx->lpVtbl->PSSetShaderResources(k->ctx, 0, 1, &srv);
      fl_draw(k, k->vs_full, ps, 1, &rt.rtv, NULL, (float)n, 1.0f);
      ID3D11ShaderResourceView *none = NULL;
      k->ctx->lpVtbl->PSSetShaderResources(k->ctx, 0, 1, &none);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(k->dev, k->ctx, rt.tex, &w, &h);
      ok = img != NULL;
      for (unsigned i = 0; i < n && ok; i++) {
         unsigned char want[4];
         fl_pos_want(n, i, (unsigned char)(n / 16.0 * 255.0 + 0.5), want); /* .w = 宽 n / 16 */
         ok = fl_px(name, img, w, i, 0, want, 2);
      }
      if (ok) {
         printf("\n    FL101 sampleinfo: count %u, positions = D3D standard %ux", n, n);
      }
      free(img);
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, name);
   fl_rt_free(&rt);
   FL_REL(srv);
   FL_REL(tex);
   FL_REL(ps);
}

/* fl101_raster_ms（-ms16 时另有 fl101_raster_ms16）：画到 n 采样 RT（每像素各采样同值）→ ResolveSubresource → 读回 */
static void
test_fl101_raster_ms_n(flkit_t *k, unsigned n, const char *name)
{
   step_begin(name);
   if (fl_msaa_skip(k, name)) {
      return;
   }
   if (n == 16u && fl_ms16_missing(k, name)) {
      printf("\n");
      fl_count(1, 0, name);
      return;
   }
   ID3D11PixelShader *ps = NULL;
   fl_rt_t ms, ss;
   memset(&ms, 0, sizeof(ms));
   memset(&ss, 0, sizeof(ss));
   int rc = k->have_vs > 0 ? fl_ps(k->dev, HLSL_FL_RSINFO, "ps_rs", &ps) : k->have_vs;
   int ok = rc > 0 && fl_rt(k->dev, n, 1, n, &ms) && fl_rt(k->dev, n, 1, 1, &ss);
   if (ok) {
      const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      k->ctx->lpVtbl->ClearRenderTargetView(k->ctx, ms.rtv, black);
      fl_draw(k, k->vs_full, ps, 1, &ms.rtv, NULL, (float)n, 1.0f);
      k->ctx->lpVtbl->OMSetRenderTargets(k->ctx, 0, NULL, NULL);
      k->ctx->lpVtbl->ResolveSubresource(k->ctx, (ID3D11Resource *)ss.tex, 0, (ID3D11Resource *)ms.tex, 0,
                                         DXGI_FORMAT_R8G8B8A8_UNORM);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(k->dev, k->ctx, ss.tex, &w, &h);
      ok = img != NULL;
      for (unsigned i = 0; i < n && ok; i++) {
         unsigned char want[4];
         fl_pos_want(n, i, 255, want);
         ok = fl_px(name, img, w, i, 0, want, 2);
      }
      if (ok) {
         printf("\n    FL101 raster_ms: rasterizer count %u + standard positions, resolved", n);
      }
      free(img);
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, name);
   fl_rt_free(&ss);
   fl_rt_free(&ms);
   FL_REL(ps);
}

static void
run_fl101(IDXGIAdapter1 *ad)
{
   static const D3D_FEATURE_LEVEL fl_101[] = { D3D_FEATURE_LEVEL_10_1 };
   static const D3D_FEATURE_LEVEL fl_list[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
   flkit_t k;
   memset(&k, 0, sizeof(k));

   step_begin("fl101_dev_101");
   D3D_FEATURE_LEVEL got = (D3D_FEATURE_LEVEL)0;
   HRESULT hr = probe_create_device(ad, 0, fl_101, 1, &k.dev, &got, &k.ctx);
   printf("\n    FL101 req={10_1} hr=0x%08lx fl=%s\n", (unsigned long)hr, SUCCEEDED(hr) ? fl_name(got) : "-");
   int ok = SUCCEEDED(hr) && k.dev != NULL && got == D3D_FEATURE_LEVEL_10_1;
   if (ok) {
      step_ok();
   } else {
      step_fail("no FL 10_1 device");
   }
   count(ok, "fl101_dev_101");

   step_begin("fl101_dev_list");
   ID3D11Device *d2 = NULL;
   ID3D11DeviceContext *c2 = NULL;
   D3D_FEATURE_LEVEL got2 = (D3D_FEATURE_LEVEL)0;
   hr = probe_create_device(ad, 0, fl_list, 3, &d2, &got2, &c2);
   printf("\n    FL101 req={11_0,10_1,10_0} hr=0x%08lx fl=%s\n", (unsigned long)hr, SUCCEEDED(hr) ? fl_name(got2) : "-");
   int ok2 = SUCCEEDED(hr) && d2 != NULL && got2 >= D3D_FEATURE_LEVEL_10_1;
   if (ok2) {
      step_ok();
   } else {
      step_fail("FL below 10_1");
   }
   count(ok2, "fl101_dev_list");
   FL_REL(c2);
   FL_REL(d2);

   static const char *const items[] = { "fl101_msaa_caps", "fl101_indep_blend", "fl101_cube_array", "fl101_gather4",
                                        "fl101_lod",       "fl101_ms_depth",    "fl101_sampleinfo", "fl101_raster_ms" };
   if (!ok) {
      printf("    FL101 capability items skipped: no FL 10_1 device\n");
      for (unsigned i = 0; i < sizeof(items) / sizeof(items[0]); i++) {
         count_skip(items[i]);
      }
      if (g_fl_ms16) {
         count_skip("fl101_sampleinfo16");
         count_skip("fl101_raster_ms16");
      }
      FL_REL(k.ctx);
      FL_REL(k.dev);
      return;
   }

   /* 公共件：两个 VS（vs_4_1）、CULL_NONE 光栅态、点 / 线性采样器 */
   step_begin("fl101 kit");
   UINT q4 = 0;
   k.dev->lpVtbl->CheckMultisampleQualityLevels(k.dev, DXGI_FORMAT_R8G8B8A8_UNORM, 4, &q4);
   k.msaa4 = q4 > 0;
   int rv1 = fl_vs(k.dev, HLSL_VS_FULL, "vs_full", &k.vs_full);
   int rv2 = rv1 > 0 ? fl_vs(k.dev, HLSL_VS_Z, "vs_z", &k.vs_z) : rv1;
   k.have_vs = rv1 < 0 || rv2 < 0 ? -1 : (rv1 > 0 && rv2 > 0 ? 1 : 0);
   D3D11_RASTERIZER_DESC rd;
   memset(&rd, 0, sizeof(rd));
   rd.FillMode = D3D11_FILL_SOLID;
   rd.CullMode = D3D11_CULL_NONE;
   rd.DepthClipEnable = TRUE;
   rd.MultisampleEnable = TRUE;
   hr = k.dev->lpVtbl->CreateRasterizerState(k.dev, &rd, &k.rs);
   D3D11_SAMPLER_DESC sd;
   memset(&sd, 0, sizeof(sd));
   sd.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
   sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
   sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
   sd.MaxLOD = D3D11_FLOAT32_MAX;
   if (SUCCEEDED(hr)) {
      hr = k.dev->lpVtbl->CreateSamplerState(k.dev, &sd, &k.samp_point);
   }
   sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
   if (SUCCEEDED(hr)) {
      hr = k.dev->lpVtbl->CreateSamplerState(k.dev, &sd, &k.samp_linear);
   }
   printf("\n    FL101 kit: 4x MSAA levels (R8G8B8A8_UNORM) = %u, vertex shaders %s, states hr=0x%08lx\n", q4,
          k.have_vs > 0 ? "ok" : k.have_vs == 0 ? "SKIP (no compiler)" : "FAILED", (unsigned long)hr);
   if (FAILED(hr)) {
      step_fail("rasterizer / sampler state creation failed");
      k.have_vs = -1; /* 下面的着色器项全按 FAIL 记 */
   } else if (k.have_vs < 0) {
      step_fail("CreateVertexShader (vs_4_1) failed");
   } else {
      step_ok();
   }

   test_fl101_msaa_caps(&k);
   test_fl101_indep_blend(&k);
   test_fl101_cube_array(&k);
   test_fl101_gather4(&k);
   test_fl101_lod(&k);
   test_fl101_ms_depth(&k);
   test_fl101_sampleinfo_n(&k, 4u, "fl101_sampleinfo");
   test_fl101_raster_ms_n(&k, 4u, "fl101_raster_ms");
   if (g_fl_ms16) {
      test_fl101_sampleinfo_n(&k, 16u, "fl101_sampleinfo16");
      test_fl101_raster_ms_n(&k, 16u, "fl101_raster_ms16");
   }

   if (k.ctx != NULL) {
      k.ctx->lpVtbl->ClearState(k.ctx);
   }
   FL_REL(k.samp_linear);
   FL_REL(k.samp_point);
   FL_REL(k.rs);
   FL_REL(k.vs_z);
   FL_REL(k.vs_full);
   FL_REL(k.ctx);
   FL_REL(k.dev);
}

/* ---- -gs：几何着色器判据 --------------------------------------------------------------------------------------------
 * 几何着色器是 FL 10_0 起的必需能力 ，着色器一律 *_4_0。
 * 公共件：64x64 R8G8B8A8_UNORM 渲染目标（每项先清成 (0,0,0,0)）、CULL_NONE、vs_gs（POSITION float2 + COLOR float4 原样
 * 输出）、ps_gs（输出颜色；每个图元的顶点同色，插值不改值）。每项自建 IMMUTABLE 顶点缓冲，每顶点 6 个 float（x, y, r, g, b, a）。
 * 每项的 GS 都改动了输入（放大、展开、换色或丢弃）：驱动不执行 GS、直接把 VS 输出送去光栅化时，读回一定不符。 */
#define GS_RT 64u
#define GS_TOL 2
#define HLSL_GVO "struct GVO { float4 p : SV_Position; float4 c : COLOR0; };\n"
#define HLSL_GS_VS HLSL_GVO                                                                                          \
   "GVO vs_gs(float2 pos : POSITION, float4 col : COLOR) { GVO o; o.p = float4(pos, 0.0f, 1.0f); o.c = col;\n"      \
   "  return o; }\n"
#define HLSL_GS_PS HLSL_GVO "float4 ps_gs(GVO i) : SV_Target { return i.c; }\n"
/* gs_passthru：三角形输入、三角形输出，xy 放大 2 倍（顶点缓冲给的是半尺寸） */
#define HLSL_GS_PASS HLSL_GVO                                                                                        \
   "[maxvertexcount(3)] void gs_pass(triangle GVO v[3], inout TriangleStream<GVO> s) {\n"                           \
   "  [unroll] for (uint i = 0; i < 3; i++) { GVO o = v[i]; o.p.xy = o.p.xy * 2.0f; s.Append(o); } }\n"
/* 原样直通的 GS（条带项用：判据按未变换的几何写，仅验 IA / 切断 / 实例化） */
#define HLSL_GS_PLAIN HLSL_GVO                                                                                       \
   "[maxvertexcount(3)] void gs_plain(triangle GVO v[3], inout TriangleStream<GVO> s) {\n"                          \
   "  [unroll] for (uint i = 0; i < 3; i++) { s.Append(v[i]); } }\n"
/* gs_point_sprite：每个点展开成边长 0.5（NDC）的四边形（4 顶点的带） */
#define HLSL_GS_SPRITE HLSL_GVO                                                                                      \
   "[maxvertexcount(4)] void gs_sprite(point GVO v[1], inout TriangleStream<GVO> s) { GVO o = v[0];\n"              \
   "  o.p = v[0].p + float4(-0.25f, -0.25f, 0.0f, 0.0f); s.Append(o);\n"                                             \
   "  o.p = v[0].p + float4(-0.25f, 0.25f, 0.0f, 0.0f); s.Append(o);\n"                                              \
   "  o.p = v[0].p + float4(0.25f, -0.25f, 0.0f, 0.0f); s.Append(o);\n"                                              \
   "  o.p = v[0].p + float4(0.25f, 0.25f, 0.0f, 0.0f); s.Append(o); }\n"
/* gs_restart：一个点输出两条 4 顶点的带，中间 RestartStrip；第二条换色（.bgra）。不断带时会多出两个三角形盖住中间的空隙 */
#define HLSL_GS_RESTART HLSL_GVO                                                                                     \
   "[maxvertexcount(8)] void gs_restart(point GVO v[1], inout TriangleStream<GVO> s) { GVO o = v[0];\n"             \
   "  [unroll] for (uint k = 0; k < 2; k++) {\n"                                                                     \
   "    float x0 = k == 0 ? -0.75f : 0.25f; o.c = k == 0 ? v[0].c : v[0].c.bgra;\n"                                  \
   "    o.p = float4(x0, -0.5f, 0.0f, 1.0f); s.Append(o); o.p = float4(x0, 0.5f, 0.0f, 1.0f); s.Append(o);\n"        \
   "    o.p = float4(x0 + 0.5f, -0.5f, 0.0f, 1.0f); s.Append(o); o.p = float4(x0 + 0.5f, 0.5f, 0.0f, 1.0f);\n"       \
   "    s.Append(o); s.RestartStrip(); } }\n"
/* gs_cull：首顶点 alpha < 0.5 的图元输出 0 个顶点；保留的图元 alpha 置为 1 */
#define HLSL_GS_CULL HLSL_GVO                                                                                        \
   "[maxvertexcount(3)] void gs_cull(triangle GVO v[3], inout TriangleStream<GVO> s) {\n"                           \
   "  if (v[0].c.a < 0.5f) return;\n"                                                                                \
   "  [unroll] for (uint i = 0; i < 3; i++) { GVO o = v[i]; o.c.a = 1.0f; s.Append(o); } }\n"
/* gs_primid：颜色仅由 SV_PrimitiveID 决定（顶点颜色不用） */
#define HLSL_GS_PRIMID HLSL_GVO                                                                                      \
   "[maxvertexcount(3)]\n"                                                                                           \
   "void gs_primid(triangle GVO v[3], uint id : SV_PrimitiveID, inout TriangleStream<GVO> s) {\n"                    \
   "  float4 c = float4((float)(id * 30u + 15u), (float)(240u - id * 30u), (float)((id & 1u) * 255u), 255.0f);\n"     \
   "  [unroll] for (uint i = 0; i < 3; i++) { GVO o = v[i]; o.c = c / 255.0f; s.Append(o); } }\n"
/* gs_adjacency：TRIANGLELIST_ADJ，v[0]/v[2]/v[4] 是图元本身，v[1]/v[3]/v[5] 是邻接顶点 ；
 * 两组各输出一个三角形 */
#define HLSL_GS_ADJ HLSL_GVO                                                                                         \
   "[maxvertexcount(6)] void gs_adj(triangleadj GVO v[6], inout TriangleStream<GVO> s) {\n"                         \
   "  s.Append(v[0]); s.Append(v[2]); s.Append(v[4]); s.RestartStrip();\n"                                           \
   "  s.Append(v[1]); s.Append(v[3]); s.Append(v[5]); }\n"
/* TRIANGLESTRIP_ADJ 的 GS 输入（triangleadj 6 个顶点）。图元本身的顶点在偶数位、
 * 邻接顶点在奇数位 ，
 * 这里只输出图元本身（v0/v2/v4），邻接顶点不画 */
#define HLSL_GS_ADJ_STRIP HLSL_GVO                                                                                   \
   "[maxvertexcount(3)] void gs_adj_strip(triangleadj GVO v[6], inout TriangleStream<GVO> s) {\n"                    \
   "  s.Append(v[0]); s.Append(v[2]); s.Append(v[4]); }\n"
/* gs_streamout：三角形原样输出、颜色换成 .bgra；流输出抓 SV_Position + COLOR0，同时光栅化（RasterizedStream 0） */
#define HLSL_GS_SO HLSL_GVO                                                                                          \
   "[maxvertexcount(3)] void gs_so(triangle GVO v[3], inout TriangleStream<GVO> s) {\n"                             \
   "  [unroll] for (uint i = 0; i < 3; i++) { GVO o = v[i]; o.c = v[i].c.bgra; s.Append(o); } }\n"
/* gs_so_dynamic：输出数量随输入变化的 GS 加流输出。首顶点的 alpha × 4 = 本图元输出几个
 * 三角形（0～3，运行时才知道）；每个输出三角形 Append 三个顶点后 RestartStrip，单独成图元——前缀和与
 * 流输出偏移因此按图元累加。第 k 个输出三角形向下挪 0.5（一行格子），蓝通道 = (k+1)/4 */
#define HLSL_GS_SO_DYN HLSL_GVO                                                                                      \
   "[maxvertexcount(9)] void gs_so_dyn(triangle GVO v[3], inout TriangleStream<GVO> s) {\n"                         \
   "  uint n = (uint)(v[0].c.a * 4.0f + 0.5f);\n"                                                                   \
   "  [unroll] for (uint k = 0; k < 3; k++) {\n"                                                                     \
   "    if (k < n) { GVO o; float2 d = float2(0.0f, -0.5f * (float)k);\n"                                            \
   "      o.c = float4(v[0].c.r, v[0].c.g, (float)(k + 1) * 0.25f, 1.0f);\n"                                        \
   "      o.p = float4(v[0].p.xy + d, 0.0f, 1.0f); s.Append(o);\n"                                                   \
   "      o.p = float4(v[1].p.xy + d, 0.0f, 1.0f); s.Append(o);\n"                                                   \
   "      o.p = float4(v[2].p.xy + d, 0.0f, 1.0f); s.Append(o); s.RestartStrip(); } } }\n"
/* gs_max_output：一个点输出 256 个顶点的锯齿形带（仅有 SV_Position：256 x 4 = 1024 个标量，D3D10 单次调用的上限），
 * 盖满 y∈[-0.5,0.5] 的整条横带；输出被截断时右半边是空的。十九项里仅有这一项的 GS 带循环（[loop]），其余各项的循环都
 * [unroll] 展开成直线代码：循环出问题时只影响这一项（PC 实测：本 UMD 的软件档运行带循环的 GS 在 tgsi_exec 里断言） */
#define HLSL_GS_MAX "struct PVO { float4 p : SV_Position; };\n" HLSL_GVO                                             \
   "[maxvertexcount(256)] void gs_max(point GVO v[1], inout TriangleStream<PVO> s) {\n"                             \
   "  [loop] for (uint i = 0; i < 256u; i++) { PVO o; float k = (float)(i >> 1);\n"                                  \
   "    o.p = float4(k * (2.0f / 127.0f) - 1.0f, (i & 1u) != 0u ? 0.5f : -0.5f, v[0].p.z, 1.0f); s.Append(o); } }\n" \
   "float4 ps_max(float4 p : SV_Position) : SV_Target { return float4(0.0f, 1.0f, 1.0f, 1.0f); }\n"

typedef struct {
   ID3D11Device *dev;
   ID3D11DeviceContext *ctx;
   ID3D11Texture2D *rt;
   ID3D11RenderTargetView *rtv;
   ID3D11RasterizerState *rs;
   ID3D11VertexShader *vs;
   ID3D11PixelShader *ps;
   ID3D11InputLayout *layout;
   ID3DBlob *vs_code; /* vs_gs 的字节码：输入布局与 gs_so_vs 要用，留到 run_gs 末尾 */
   int ready; /* 1 = 公共件全好；0 = 没编译器（着色器项 SKIP）；-1 = 资源 / Create*Shader 失败（各项 FAIL） */
} gskit_t;

/* 读回检查的矩形：[x0,x1) x [y0,y1) 内每个像素都是 c（R,G,B,A） */
typedef struct {
   unsigned char x0, y0, x1, y1;
   unsigned char c[4];
} gs_rect_t;

#define GS_K { 0, 0, 0, 0 }
#define GS_R { 255, 0, 0, 255 }
#define GS_G { 0, 255, 0, 255 }
#define GS_B { 0, 0, 255, 255 }
#define GS_Y { 255, 255, 0, 255 }
static const unsigned char gs_red[4] = GS_R, gs_green[4] = GS_G, gs_blue[4] = GS_B, gs_yellow[4] = GS_Y;

/* 写一个顶点（6 个 float），返回下一个顶点的位置 */
static float *
gs_put(float *v, float x, float y, const unsigned char c[4])
{
   v[0] = x;
   v[1] = y;
   for (int i = 0; i < 4; i++) {
      v[2 + i] = c[i] / 255.0f;
   }
   return v + 6;
}

/* 四个象限各一个四边形（两个三角形，共 24 个顶点）：象限 q = 0 左上、1 右上、2 左下、3 右下；
 * 三角形 2q 占左下半，2q+1 占右上半 */
static void
gs_quads(float *v, const unsigned char *const c[4])
{
   for (unsigned q = 0; q < 4; q++) {
      float x0 = (q & 1u) ? 0.0f : -1.0f, y0 = (q & 2u) ? -1.0f : 0.0f;
      v = gs_put(v, x0, y0, c[q]);
      v = gs_put(v, x0 + 1.0f, y0, c[q]);
      v = gs_put(v, x0, y0 + 1.0f, c[q]);
      v = gs_put(v, x0 + 1.0f, y0, c[q]);
      v = gs_put(v, x0 + 1.0f, y0 + 1.0f, c[q]);
      v = gs_put(v, x0, y0 + 1.0f, c[q]);
   }
}

/* 编 gs_4_0 并建 GS（so != NULL 时带流输出，单缓冲、RasterizedStream 0）。src == NULL 时改用公共 VS（vs_gs）的字节码建
 * 只做流输出的 GS（ANGLE 变换反馈的写法）。1 = 好；0 = 没编译器 / 编译失败（SKIP）；-1 = Create* 失败（被测对象的错，打 hr） */
static int
gs_create(gskit_t *k, const char *src, const char *entry, const D3D11_SO_DECLARATION_ENTRY *so, UINT nso, UINT stride,
          ID3D11GeometryShader **gs)
{
   *gs = NULL;
   ID3DBlob *b = src != NULL ? compile_hlsl(src, entry, "gs_4_0") : k->vs_code;
   if (b == NULL) {
      return 0;
   }
   const void *code = b->lpVtbl->GetBufferPointer(b);
   SIZE_T len = b->lpVtbl->GetBufferSize(b);
   HRESULT hr;
   if (so != NULL) {
      hr = k->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(k->dev, code, len, so, nso, &stride, 1, 0, NULL, gs);
   } else {
      hr = k->dev->lpVtbl->CreateGeometryShader(k->dev, code, len, NULL, gs);
   }
   if (src != NULL) {
      b->lpVtbl->Release(b);
   }
   if (FAILED(hr) || *gs == NULL) {
      printf("\n    GS %s(%s, %s) failed: hr=0x%08lx",
             so != NULL ? "CreateGeometryShaderWithStreamOutput" : "CreateGeometryShader", entry,
             src != NULL ? "gs_4_0" : "vs_4_0", (unsigned long)hr);
      FL_REL(*gs);
      return -1;
   }
   return 1;
}

/* IMMUTABLE 顶点缓冲（每顶点 24 B） */
static int
gs_vb(gskit_t *k, const float *v, UINT nverts, ID3D11Buffer **vb)
{
   D3D11_BUFFER_DESC bd;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = nverts * 24u;
   bd.Usage = D3D11_USAGE_IMMUTABLE;
   bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
   D3D11_SUBRESOURCE_DATA init = { v, 0, 0 };
   *vb = NULL;
   HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, vb);
   if (FAILED(hr) || *vb == NULL) {
      printf("\n    GS CreateBuffer(vertex buffer, %u B) failed: hr=0x%08lx", bd.ByteWidth, (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 清 (0,0,0,0) → VS + GS + PS 画 nverts 个顶点 → 解绑 GS。ps == NULL 用公共的 ps_gs */
static void
gs_draw(gskit_t *k, ID3D11GeometryShader *gs, ID3D11PixelShader *ps, ID3D11Buffer *vb, UINT nverts,
        D3D11_PRIMITIVE_TOPOLOGY topo)
{
   const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)GS_RT, (float)GS_RT, 0.0f, 1.0f };
   UINT stride = 24, off = 0;
   ID3D11DeviceContext *ctx = k->ctx;
   ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
   ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &k->rtv, NULL);
   ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
   ctx->lpVtbl->RSSetState(ctx, k->rs);
   ctx->lpVtbl->IASetInputLayout(ctx, k->layout);
   ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
   ctx->lpVtbl->IASetPrimitiveTopology(ctx, topo);
   ctx->lpVtbl->VSSetShader(ctx, k->vs, NULL, 0);
   ctx->lpVtbl->GSSetShader(ctx, gs, NULL, 0);
   ctx->lpVtbl->PSSetShader(ctx, ps != NULL ? ps : k->ps, NULL, 0);
   ctx->lpVtbl->Draw(ctx, nverts, 0);
   ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
}

/* 读回渲染目标并逐个矩形核对；首个不符的像素打 got / want */
static int
gs_check(gskit_t *k, const char *item, const gs_rect_t *r, unsigned n)
{
   unsigned w = 0, h = 0;
   unsigned char *img = snap_rgba(k->dev, k->ctx, k->rt, &w, &h);
   int ok = img != NULL;
   for (unsigned i = 0; i < n && ok; i++) {
      for (unsigned y = r[i].y0; y < r[i].y1 && ok; y++) {
         for (unsigned x = r[i].x0; x < r[i].x1 && ok; x++) {
            const unsigned char *g = img + ((size_t)y * w + x) * 4;
            for (int ch = 0; ch < 4 && ok; ch++) {
               int d = (int)g[ch] - (int)r[i].c[ch];
               if (d < -GS_TOL || d > GS_TOL) {
                  printf("\n    GS %s: px(%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u (area %u)", item, x, y, g[0], g[1],
                         g[2], g[3], r[i].c[0], r[i].c[1], r[i].c[2], r[i].c[3], i);
                  ok = 0;
               }
            }
         }
      }
   }
   if (ok) {
      printf("\n    GS %s: %u areas match", item, n);
   }
   free(img);
   return ok;
}

/* 一项的通用流程：建 GS（+ 可选的专用 PS）→ 顶点缓冲 → 画 → 读回核对 */
static void
gs_item(gskit_t *k, const char *name, const char *src, const char *gs_entry, const char *ps_entry,
        D3D11_PRIMITIVE_TOPOLOGY topo, const float *verts, UINT nverts, const gs_rect_t *rects, unsigned nrects)
{
   step_begin(name);
   ID3D11GeometryShader *gs = NULL;
   ID3D11PixelShader *ps = NULL;
   ID3D11Buffer *vb = NULL;
   int rc = k->ready > 0 ? gs_create(k, src, gs_entry, NULL, 0, 0, &gs) : k->ready;
   if (rc > 0 && ps_entry != NULL) {
      ID3DBlob *b = compile_hlsl(src, ps_entry, "ps_4_0");
      rc = b != NULL ? 1 : 0;
      if (b != NULL) {
         HRESULT hr = k->dev->lpVtbl->CreatePixelShader(k->dev, b->lpVtbl->GetBufferPointer(b),
                                                       b->lpVtbl->GetBufferSize(b), NULL, &ps);
         b->lpVtbl->Release(b);
         if (FAILED(hr) || ps == NULL) {
            printf("\n    GS CreatePixelShader(%s, ps_4_0) failed: hr=0x%08lx", ps_entry, (unsigned long)hr);
            rc = -1;
         }
      }
   }
   int ok = rc > 0 && gs_vb(k, verts, nverts, &vb);
   if (ok) {
      gs_draw(k, gs, ps, vb, nverts, topo);
      ok = gs_check(k, name, rects, nrects);
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, name);
   FL_REL(vb);
   FL_REL(ps);
   FL_REL(gs);
}

static void
test_gs_passthru(gskit_t *k)
{
   /* 顶点缓冲是 (-0.25,-0.25)~(0.25,0.25) 的四边形，GS 放大到 (-0.5,-0.5)~(0.5,0.5) = 像素 16~48；
    * 三角形 A（红）占 x<y 一侧，B（绿）占 x>y 一侧（像素坐标，y 向下）。GS 没执行时图形仅有像素 24~40 */
   static const gs_rect_t r[] = {
      { 17, 34, 30, 47, GS_R }, { 34, 17, 47, 30, GS_G }, { 0, 0, 64, 14, GS_K },
      { 0, 50, 64, 64, GS_K },  { 0, 0, 14, 64, GS_K },   { 50, 0, 64, 64, GS_K },
   };
   float v[6 * 6], *p = v;
   p = gs_put(p, -0.25f, -0.25f, gs_red);
   p = gs_put(p, 0.25f, -0.25f, gs_red);
   p = gs_put(p, -0.25f, 0.25f, gs_red);
   p = gs_put(p, 0.25f, -0.25f, gs_green);
   p = gs_put(p, 0.25f, 0.25f, gs_green);
   gs_put(p, -0.25f, 0.25f, gs_green);
   gs_item(k, "gs_passthru", HLSL_GS_PASS, "gs_pass", NULL, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, v, 6, r,
           sizeof(r) / sizeof(r[0]));
}

static void
test_gs_point_sprite(gskit_t *k)
{
   /* 一次画 4 个点（四个象限中心），各展开成像素 8~24 见方的四边形；四边形之间与四周是空的 */
   static const gs_rect_t r[] = {
      { 9, 9, 23, 23, GS_R },  { 41, 9, 55, 23, GS_G },  { 9, 41, 23, 55, GS_B }, { 41, 41, 55, 55, GS_Y },
      { 0, 0, 64, 7, GS_K },   { 0, 25, 64, 39, GS_K },  { 0, 57, 64, 64, GS_K }, { 0, 0, 7, 64, GS_K },
      { 25, 0, 39, 64, GS_K }, { 57, 0, 64, 64, GS_K },
   };
   float v[4 * 6], *p = v;
   p = gs_put(p, -0.5f, 0.5f, gs_red);
   p = gs_put(p, 0.5f, 0.5f, gs_green);
   p = gs_put(p, -0.5f, -0.5f, gs_blue);
   gs_put(p, 0.5f, -0.5f, gs_yellow);
   gs_item(k, "gs_point_sprite", HLSL_GS_SPRITE, "gs_sprite", NULL, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST, v, 4, r,
           sizeof(r) / sizeof(r[0]));
}

static void
test_gs_restart(gskit_t *k)
{
   /* 带 1（红）像素 x 8~24、带 2（红的 .bgra = 蓝）x 40~56，y 都是 16~48；x 24~40 的空隙必须是空的 */
   static const gs_rect_t r[] = {
      { 9, 17, 23, 47, GS_R }, { 41, 17, 55, 47, GS_B }, { 25, 0, 39, 64, GS_K },
      { 0, 0, 64, 15, GS_K },  { 0, 49, 64, 64, GS_K },  { 0, 0, 7, 64, GS_K },  { 57, 0, 64, 64, GS_K },
   };
   float v[6];
   gs_put(v, 0.0f, 0.0f, gs_red);
   gs_item(k, "gs_restart", HLSL_GS_RESTART, "gs_restart", NULL, D3D11_PRIMITIVE_TOPOLOGY_POINTLIST, v, 1, r,
           sizeof(r) / sizeof(r[0]));
}

static void
test_gs_cull(gskit_t *k)
{
   /* 四个象限各一个四边形；右上（绿）与左下（蓝）alpha = 0 → GS 丢弃，整块必须仍是清屏的 (0,0,0,0) */
   static const unsigned char g0[4] = { 0, 255, 0, 0 }, b0[4] = { 0, 0, 255, 0 };
   static const gs_rect_t r[] = {
      { 0, 0, 32, 32, GS_R }, { 32, 0, 64, 32, GS_K }, { 0, 32, 32, 64, GS_K }, { 32, 32, 64, 64, GS_Y },
   };
   const unsigned char *const c[4] = { gs_red, g0, b0, gs_yellow };
   float v[24 * 6];
   gs_quads(v, c);
   gs_item(k, "gs_cull", HLSL_GS_CULL, "gs_cull", NULL, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, v, 24, r,
           sizeof(r) / sizeof(r[0]));
}

static void
test_gs_primid(gskit_t *k)
{
   /* 8 个三角形（四个象限各两个），颜色 = f(SV_PrimitiveID)：(30id+15, 240-30id, (id&1)*255, 255) */
   static const unsigned char gray[4] = { 128, 128, 128, 255 };
   const unsigned char *const c[4] = { gray, gray, gray, gray };
   gs_rect_t r[8];
   for (unsigned id = 0; id < 8; id++) {
      unsigned q = id / 2, qx = (q & 1u) * 32u, qy = (q >> 1) * 32u;
      unsigned x0 = (id & 1u) ? qx + 20u : qx + 4u, y0 = (id & 1u) ? qy + 4u : qy + 20u;
      r[id].x0 = (unsigned char)x0;
      r[id].y0 = (unsigned char)y0;
      r[id].x1 = (unsigned char)(x0 + 8u);
      r[id].y1 = (unsigned char)(y0 + 8u);
      r[id].c[0] = (unsigned char)(id * 30u + 15u);
      r[id].c[1] = (unsigned char)(240u - id * 30u);
      r[id].c[2] = (unsigned char)((id & 1u) * 255u);
      r[id].c[3] = 255;
   }
   float v[24 * 6];
   gs_quads(v, c);
   gs_item(k, "gs_primid", HLSL_GS_PRIMID, "gs_primid", NULL, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, v, 24, r, 8);
}

/* ---- -gs：带索引、实例化、DrawAuto、大绘制（驱动在 CPU 拆切断索引成顶点表，
 * GS 派发链放开实例数；判据在 WARP / NVIDIA / Intel 上都验证过） ---------------------------------- */

/* IMMUTABLE 索引缓冲（fmt 由调用方画的时候再传给 IASetIndexBuffer） */
static int
gs_ib(gskit_t *k, const void *idx, UINT bytes, ID3D11Buffer **ib)
{
   D3D11_BUFFER_DESC bd;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = bytes;
   bd.Usage = D3D11_USAGE_IMMUTABLE;
   bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
   D3D11_SUBRESOURCE_DATA init = { idx, 0, 0 };
   *ib = NULL;
   HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, ib);
   if (FAILED(hr) || *ib == NULL) {
      printf("\n    GS CreateBuffer(index buffer, %u B) failed: hr=0x%08lx", bd.ByteWidth, (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 清屏 → VS + GS + PS 画索引绘制 → 解绑 GS。start / bias 原样传给 DrawIndexed */
static void
gs_draw_indexed(gskit_t *k, ID3D11GeometryShader *gs, ID3D11Buffer *vb, ID3D11Buffer *ib, DXGI_FORMAT fmt,
                UINT nidx, UINT start, INT bias)
{
   const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)GS_RT, (float)GS_RT, 0.0f, 1.0f };
   UINT stride = 24, off = 0;
   ID3D11DeviceContext *ctx = k->ctx;
   ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
   ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &k->rtv, NULL);
   ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
   ctx->lpVtbl->RSSetState(ctx, k->rs);
   ctx->lpVtbl->IASetInputLayout(ctx, k->layout);
   ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
   ctx->lpVtbl->IASetIndexBuffer(ctx, ib, fmt, 0);
   ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   ctx->lpVtbl->VSSetShader(ctx, k->vs, NULL, 0);
   ctx->lpVtbl->GSSetShader(ctx, gs, NULL, 0);
   ctx->lpVtbl->PSSetShader(ctx, k->ps, NULL, 0);
   ctx->lpVtbl->DrawIndexed(ctx, nidx, start, bias);
   ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
}

/* gs_indexed：三角形列表、16 位索引、非零 StartIndexLocation 与负的 BaseVertexLocation。
 * 顶点缓冲 0..5 行 = gs_passthru 的四边形（GS 放大 2 倍后的判据与 gs_passthru 相同），
 * 6、7 行是蓝色诱饵（位置与 0、1 行相同）。IB = {9,9, 1,2,3, 4,5,6}，start = 2、bias = -1：
 * 实际取行 0..5；忽略 bias 会取到诱饵行 6，忽略 start 会取到 9、9（行 8、9，越界） */
static void
test_gs_indexed(gskit_t *k)
{
   static const gs_rect_t r[] = {
      { 17, 34, 30, 47, GS_R }, { 34, 17, 47, 30, GS_G }, { 0, 0, 64, 14, GS_K },
      { 0, 50, 64, 64, GS_K },  { 0, 0, 14, 64, GS_K },   { 50, 0, 64, 64, GS_K },
   };
   float v[8 * 6], *p = v;
   p = gs_put(p, -0.25f, -0.25f, gs_red);
   p = gs_put(p, 0.25f, -0.25f, gs_red);
   p = gs_put(p, -0.25f, 0.25f, gs_red);
   p = gs_put(p, 0.25f, -0.25f, gs_green);
   p = gs_put(p, 0.25f, 0.25f, gs_green);
   p = gs_put(p, -0.25f, 0.25f, gs_green);
   p = gs_put(p, -0.25f, -0.25f, gs_blue); /* 诱饵：bias 被忽略时混入 */
   gs_put(p, 0.25f, -0.25f, gs_blue);
   static const uint16_t ib[8] = { 9, 9, 1, 2, 3, 4, 5, 6 };

   step_begin("gs_indexed");
   ID3D11GeometryShader *gs = NULL;
   ID3D11Buffer *vb = NULL, *ibuf = NULL;
   int rc = k->ready > 0 ? gs_create(k, HLSL_GS_PASS, "gs_pass", NULL, 0, 0, &gs) : k->ready;
   int ok = rc > 0 && gs_vb(k, v, 8, &vb) && gs_ib(k, ib, sizeof(ib), &ibuf);
   if (ok) {
      gs_draw_indexed(k, gs, vb, ibuf, DXGI_FORMAT_R16_UINT, 6, 2, -1);
      ok = gs_check(k, "gs_indexed", r, sizeof(r) / sizeof(r[0]));
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "gs_indexed");
   FL_REL(ibuf);
   FL_REL(vb);
   FL_REL(gs);
}

/* gs_indexed_strip16 / gs_indexed_strip32：带切断索引的三角形带（16 位 / 32 位各一次）。
 * 两个四边形：左红（顶点 0..3）、右绿（顶点 4..7），IB = {0,1,2,3, CUT, 4,5,6,7}。
 * 顶点按 左下、左上、右下、右上 排，两个三角形都是顺时针（D3D 缺省正面 = 顺时针），光栅
 * 态用 CULL_BACK：切断后奇偶不从头算时第二个四边形的奇数三角形绕向翻转被剔掉；切断被
 * 忽略时两个四边形会跨切断点连出一条歪带。判据：两个四边形填满、中间与四周空 */
static void
test_gs_indexed_strip(gskit_t *k, const char *name, const void *ib, UINT ib_bytes, DXGI_FORMAT fmt,
                      uint32_t cut)
{
   static const gs_rect_t r[] = {
      { 5, 20, 27, 44, GS_R },  { 37, 20, 59, 44, GS_G }, { 29, 0, 35, 64, GS_K },
      { 0, 0, 64, 15, GS_K },   { 0, 49, 64, 64, GS_K },  { 0, 0, 2, 64, GS_K },  { 62, 0, 64, 64, GS_K },
   };
   (void)r;
   float v[8 * 6], *p = v;
   p = gs_put(p, -0.9f, -0.5f, gs_red); /* 0 左下 */
   p = gs_put(p, -0.9f, 0.5f, gs_red);  /* 1 左上 */
   p = gs_put(p, -0.1f, -0.5f, gs_red); /* 2 右下 */
   p = gs_put(p, -0.1f, 0.5f, gs_red);  /* 3 右上 */
   p = gs_put(p, 0.1f, -0.5f, gs_green); /* 4 左下 */
   p = gs_put(p, 0.1f, 0.5f, gs_green);  /* 5 左上 */
   p = gs_put(p, 0.9f, -0.5f, gs_green); /* 6 右下 */
   gs_put(p, 0.9f, 0.5f, gs_green);      /* 7 右上 */
   uint32_t ib32[9];
   uint16_t ib16[9];
   const void *ibp = ib;
   if (fmt == DXGI_FORMAT_R32_UINT) {
      for (unsigned i = 0; i < 9; i++) {
         ib32[i] = i == 4 ? cut : ((const uint16_t *)ib)[i];
      }
      ibp = ib32;
      ib_bytes = sizeof(ib32);
   } else {
      for (unsigned i = 0; i < 9; i++) {
         ib16[i] = i == 4 ? (uint16_t)cut : ((const uint16_t *)ib)[i];
      }
      ibp = ib16;
      ib_bytes = sizeof(ib16);
   }

   step_begin(name);
   ID3D11GeometryShader *gs = NULL;
   ID3D11Buffer *vb = NULL, *ibuf = NULL;
   ID3D11RasterizerState *rs = NULL;
   int rc = k->ready > 0 ? gs_create(k, HLSL_GS_PLAIN, "gs_plain", NULL, 0, 0, &gs) : k->ready;
   int ok = rc > 0 && gs_vb(k, v, 8, &vb) && gs_ib(k, ibp, ib_bytes, &ibuf);
   if (ok) { /* 本项专用光栅态：CULL_BACK（套件缺省 CULL_NONE） */
      D3D11_RASTERIZER_DESC rd;
      memset(&rd, 0, sizeof(rd));
      rd.FillMode = D3D11_FILL_SOLID;
      rd.CullMode = D3D11_CULL_BACK;
      rd.DepthClipEnable = TRUE;
      HRESULT hr = k->dev->lpVtbl->CreateRasterizerState(k->dev, &rd, &rs);
      if (FAILED(hr) || rs == NULL) {
         printf("\n    GS CreateRasterizerState(CULL_BACK) failed: hr=0x%08lx", (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)GS_RT, (float)GS_RT, 0.0f, 1.0f };
      UINT stride = 24, off = 0;
      ID3D11DeviceContext *ctx = k->ctx;
      ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
      ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &k->rtv, NULL);
      ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
      ctx->lpVtbl->RSSetState(ctx, rs);
      ctx->lpVtbl->IASetInputLayout(ctx, k->layout);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
      ctx->lpVtbl->IASetIndexBuffer(ctx, ibuf, fmt, 0);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
      ctx->lpVtbl->VSSetShader(ctx, k->vs, NULL, 0);
      ctx->lpVtbl->GSSetShader(ctx, gs, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, k->ps, NULL, 0);
      ctx->lpVtbl->DrawIndexed(ctx, 9, 0, 0);
      ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
      ctx->lpVtbl->RSSetState(ctx, k->rs); /* 还给套件态 */
      ok = gs_check(k, name, r, sizeof(r) / sizeof(r[0]));
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, name);
   FL_REL(rs);
   FL_REL(ibuf);
   FL_REL(vb);
   FL_REL(gs);
}

/* gs_instanced：DrawInstanced(6, 2, 0, 1)：每实例 2 个三角形（primid 0 左、primid 1 右），
 * StartInstanceLocation = 1，实例缓冲 = { 诱饵 7.0f, 0.0f, 0.9f }（实例 0 用 [1] = 0.0，
 * 实例 1 用 [2] = 0.9，三角形 x 平移）。颜色仅由 SV_PrimitiveID 决定：每个实例都从 0 数，
 * 实例 1 的两个三角形颜色应与实例 0 相同（primid 不从 0 重数时会是 id 2、3 的颜色）。
 * 实例缓冲没加 StartInstanceLocation 的基准时，实例 0 会平移 7.0（诱饵值）、实例 1 不移动 */
#define HLSL_GS_VS_IOFF HLSL_GVO                                                                                         \
   "GVO vs_ioff(float2 pos : POSITION, float4 col : COLOR, float ioff : INSTANCE_X) { GVO o;\n"                          \
   "  o.p = float4(pos.x + ioff, pos.y, 0.0f, 1.0f); o.c = col; return o; }\n"
static void
test_gs_instanced(gskit_t *k)
{
   static const unsigned char c0[4] = { 15, 240, 0, 255 }, c1[4] = { 45, 210, 255, 255 };
   /* 每实例 2 个等腰三角形（底在 y = -0.5、尖顶 y = 0.2），primid 0 在左、primid 1 在右；
    * 判据矩形取底部最宽的 y 42..46 一段。实例缓冲 = { 诱饵 7.0, 0.0, 0.9 }，
    * StartInstanceLocation = 1：实例 0 用 [1] = 0.0、实例 1 用 [2] = 0.9（x 平移） */
   static const gs_rect_t r[] = {
      { 6, 42, 14, 46, { 15, 240, 0, 255 } },  { 22, 42, 28, 46, { 45, 210, 255, 255 } },
      { 35, 42, 44, 46, { 15, 240, 0, 255 } }, { 50, 42, 60, 46, { 45, 210, 255, 255 } },
      { 16, 10, 20, 40, GS_K },  { 31, 20, 32, 36, GS_K }, { 46, 10, 49, 40, GS_K },
      { 0, 0, 64, 12, GS_K },    { 0, 54, 64, 64, GS_K },  { 0, 0, 2, 64, GS_K },  { 62, 0, 64, 64, GS_K },
   };
   float v[6 * 6], *p = v;
   p = gs_put(p, -0.9f, -0.5f, c0);
   p = gs_put(p, -0.45f, -0.5f, c0);
   p = gs_put(p, -0.675f, 0.2f, c0);
   p = gs_put(p, -0.4f, -0.5f, c1);
   p = gs_put(p, 0.05f, -0.5f, c1);
   gs_put(p, -0.175f, 0.2f, c1);
   static const float ioff[3] = { 7.0f, 0.0f, 0.9f };

   step_begin("gs_instanced");
   ID3D11GeometryShader *gs = NULL;
   ID3D11VertexShader *vs = NULL;
   ID3D11InputLayout *lay = NULL;
   ID3D11Buffer *vb = NULL, *vbi = NULL;
   int rc = k->ready > 0 ? gs_create(k, HLSL_GS_PRIMID, "gs_primid", NULL, 0, 0, &gs) : k->ready;
   int ok = rc > 0;
   if (ok) {
      ID3DBlob *b = compile_hlsl(HLSL_GS_VS_IOFF, "vs_ioff", "vs_4_0");
      ok = b != NULL;
      if (b != NULL) {
         static const D3D11_INPUT_ELEMENT_DESC ie[3] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "INSTANCE_X", 0, DXGI_FORMAT_R32_FLOAT, 1, 0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
         };
         const void *vc = b->lpVtbl->GetBufferPointer(b);
         SIZE_T vl = b->lpVtbl->GetBufferSize(b);
         HRESULT hr = k->dev->lpVtbl->CreateVertexShader(k->dev, vc, vl, NULL, &vs);
         if (SUCCEEDED(hr)) {
            hr = k->dev->lpVtbl->CreateInputLayout(k->dev, ie, 3, vc, vl, &lay);
         }
         if (FAILED(hr)) {
            printf("\n    GS CreateVertexShader/InputLayout(vs_ioff) failed: hr=0x%08lx", (unsigned long)hr);
            ok = 0;
         }
         b->lpVtbl->Release(b);
      }
   }
   ok = ok && gs_vb(k, v, 6, &vb);
   if (ok) {
      D3D11_BUFFER_DESC bd;
      memset(&bd, 0, sizeof(bd));
      bd.ByteWidth = sizeof(ioff);
      bd.Usage = D3D11_USAGE_IMMUTABLE;
      bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
      D3D11_SUBRESOURCE_DATA init = { ioff, 0, 0 };
      HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, &vbi);
      if (FAILED(hr) || vbi == NULL) {
         printf("\n    GS CreateBuffer(instance data, 12 B) failed: hr=0x%08lx", (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)GS_RT, (float)GS_RT, 0.0f, 1.0f };
      UINT stride = 24, off = 0, istride = 4, ioff0 = 0;
      ID3D11DeviceContext *ctx = k->ctx;
      ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
      ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &k->rtv, NULL);
      ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
      ctx->lpVtbl->RSSetState(ctx, k->rs);
      ctx->lpVtbl->IASetInputLayout(ctx, lay);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 1, 1, &vbi, &istride, &ioff0);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->VSSetShader(ctx, vs, NULL, 0);
      ctx->lpVtbl->GSSetShader(ctx, gs, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, k->ps, NULL, 0);
      ctx->lpVtbl->DrawInstanced(ctx, 6, 2, 0, 1);
      ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
      ok = gs_check(k, "gs_instanced", r, sizeof(r) / sizeof(r[0])) && ok;
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "gs_instanced");
   FL_REL(vbi);
   FL_REL(vb);
   FL_REL(lay);
   FL_REL(vs);
   FL_REL(gs);
}

/* gs_indexed_instanced：DrawIndexedInstanced(24, 2, 0, 0, 0)，恒等 16 位索引。GS 用
 * gs_cull（输出数量不定的动态拓扑 + count 着色器一类）：每个实例丢掉 alpha = 0 的两个象限。
 * 两个实例画同一幅图，判据与 gs_cull 相同（红、黄两个象限，另两个保持清屏色） */
static void
test_gs_indexed_instanced(gskit_t *k)
{
   static const gs_rect_t r[] = {
      { 0, 0, 32, 32, GS_R }, { 32, 0, 64, 32, GS_K }, { 0, 32, 32, 64, GS_K }, { 32, 32, 64, 64, GS_Y },
   };
   static const unsigned char g0[4] = { 0, 255, 0, 0 }, b0[4] = { 0, 0, 255, 0 };
   const unsigned char *const c[4] = { gs_red, g0, b0, gs_yellow };
   float v[24 * 6];
   uint16_t ib[24];
   gs_quads(v, c);
   for (unsigned i = 0; i < 24; i++) {
      ib[i] = (uint16_t)i;
   }

   step_begin("gs_indexed_instanced");
   ID3D11GeometryShader *gs = NULL;
   ID3D11Buffer *vb = NULL, *ibuf = NULL;
   int rc = k->ready > 0 ? gs_create(k, HLSL_GS_CULL, "gs_cull", NULL, 0, 0, &gs) : k->ready;
   int ok = rc > 0 && gs_vb(k, v, 24, &vb) && gs_ib(k, ib, sizeof(ib), &ibuf);
   if (ok) {
      const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)GS_RT, (float)GS_RT, 0.0f, 1.0f };
      UINT stride = 24, off = 0;
      ID3D11DeviceContext *ctx = k->ctx;
      ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
      ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &k->rtv, NULL);
      ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
      ctx->lpVtbl->RSSetState(ctx, k->rs);
      ctx->lpVtbl->IASetInputLayout(ctx, k->layout);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
      ctx->lpVtbl->IASetIndexBuffer(ctx, ibuf, DXGI_FORMAT_R16_UINT, 0);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->VSSetShader(ctx, k->vs, NULL, 0);
      ctx->lpVtbl->GSSetShader(ctx, gs, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, k->ps, NULL, 0);
      ctx->lpVtbl->DrawIndexedInstanced(ctx, 24, 2, 0, 0, 0);
      ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
      ok = gs_check(k, "gs_indexed_instanced", r, sizeof(r) / sizeof(r[0]));
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "gs_indexed_instanced");
   FL_REL(ibuf);
   FL_REL(vb);
   FL_REL(gs);
}

/* gs_drawauto：先只用 VS 流输出（gs_so_vs 的写法：VS 字节码 + SO 声明）把 6 个顶点写进
 * 流输出缓冲（= gs_passthru 的半个四边形），再以该缓冲为 0 号顶点缓冲（32 B/顶点：
 * SV_Position + COLOR0）绑上放大 2 倍的 GS 调 DrawAuto。画出整幅 = gs_passthru 的判据；
 * 顶点数算错（多画读到哨兵、少画缺三角形）或 GS 没执行都读回不符。第二阶段用专用的
 * float4 位置 VS 与输入布局（流输出顶点是 32 B：位置 float4 + 颜色 float4） */
#define HLSL_GS_VS_P4 HLSL_GVO                                                                                         \
   "GVO vs_p4(float4 pos : POSITION, float4 col : COLOR) { GVO o;\n"                                                   \
   "  o.p = pos; o.c = col; return o; }\n"
static void
test_gs_drawauto(gskit_t *k)
{
   static const gs_rect_t r[] = {
      { 17, 34, 30, 47, GS_R }, { 34, 17, 47, 30, GS_G }, { 0, 0, 64, 14, GS_K },
      { 0, 50, 64, 64, GS_K },  { 0, 0, 14, 64, GS_K },   { 50, 0, 64, 64, GS_K },
   };
   float v[6 * 6], *p = v;
   p = gs_put(p, -0.25f, -0.25f, gs_red);
   p = gs_put(p, 0.25f, -0.25f, gs_red);
   p = gs_put(p, -0.25f, 0.25f, gs_red);
   p = gs_put(p, 0.25f, -0.25f, gs_green);
   p = gs_put(p, 0.25f, 0.25f, gs_green);
   gs_put(p, -0.25f, 0.25f, gs_green);
   static const D3D11_SO_DECLARATION_ENTRY so[2] = { { 0, "SV_Position", 0, 0, 4, 0 }, { 0, "COLOR", 0, 0, 4, 0 } };
   UINT stride = 32;

   step_begin("gs_drawauto");
   ID3D11GeometryShader *sogs = NULL, *gs = NULL;
   ID3D11VertexShader *vs4 = NULL;
   ID3D11InputLayout *lay4 = NULL;
   ID3D11Buffer *vb = NULL, *sob = NULL;
   int rc = k->ready > 0 ? gs_create(k, NULL, "vs_gs", so, 2, stride, &sogs) : k->ready;
   int ok = rc > 0 && gs_create(k, HLSL_GS_PASS, "gs_pass", NULL, 0, 0, &gs) > 0;
   ok = ok && gs_vb(k, v, 6, &vb);
   if (ok) {
      ID3DBlob *b = compile_hlsl(HLSL_GS_VS_P4, "vs_p4", "vs_4_0");
      ok = b != NULL;
      if (b != NULL) {
         static const D3D11_INPUT_ELEMENT_DESC ie[2] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
         };
         const void *vc = b->lpVtbl->GetBufferPointer(b);
         SIZE_T vl = b->lpVtbl->GetBufferSize(b);
         HRESULT hr = k->dev->lpVtbl->CreateVertexShader(k->dev, vc, vl, NULL, &vs4);
         if (SUCCEEDED(hr)) {
            hr = k->dev->lpVtbl->CreateInputLayout(k->dev, ie, 2, vc, vl, &lay4);
         }
         if (FAILED(hr)) {
            printf("\n    GS CreateVertexShader/InputLayout(vs_p4) failed: hr=0x%08lx", (unsigned long)hr);
            ok = 0;
         }
         b->lpVtbl->Release(b);
      }
   }
   if (ok) {
      uint32_t init_words[64];
      for (unsigned i = 0; i < 64; i++) {
         init_words[i] = 0xA5A5A5A5u;
      }
      D3D11_SUBRESOURCE_DATA init = { init_words, 0, 0 };
      D3D11_BUFFER_DESC bd;
      memset(&bd, 0, sizeof(bd));
      bd.ByteWidth = sizeof(init_words);
      bd.Usage = D3D11_USAGE_DEFAULT;
      bd.BindFlags = D3D11_BIND_STREAM_OUTPUT | D3D11_BIND_VERTEX_BUFFER;
      HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, &sob);
      if (FAILED(hr) || sob == NULL) {
         printf("\n    GS CreateBuffer(STREAM_OUTPUT|VERTEX, 256 B) failed: hr=0x%08lx", (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)GS_RT, (float)GS_RT, 0.0f, 1.0f };
      UINT vstride = 24, voff = 0, soff = 0, vbo_stride = 32, vbo_off = 0;
      ID3D11DeviceContext *ctx = k->ctx;
      /* 第一步：VS 流输出写 6 个顶点（没有真 GS，GSSetShader(sogs) 是空 GS + SO 声明） */
      ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
      ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &k->rtv, NULL);
      ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
      ctx->lpVtbl->RSSetState(ctx, k->rs);
      ctx->lpVtbl->IASetInputLayout(ctx, k->layout);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &vstride, &voff);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->VSSetShader(ctx, k->vs, NULL, 0);
      ctx->lpVtbl->GSSetShader(ctx, sogs, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, k->ps, NULL, 0);
      ctx->lpVtbl->SOSetTargets(ctx, 1, &sob, &soff);
      ctx->lpVtbl->Draw(ctx, 6, 0);
      ctx->lpVtbl->SOSetTargets(ctx, 0, NULL, NULL);
      ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
      /* 第二步：流输出缓冲当顶点缓冲，绑真 GS，DrawAuto（顶点数 = 192 B / 32 B = 6） */
      ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
      ctx->lpVtbl->IASetInputLayout(ctx, lay4);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &sob, &vbo_stride, &vbo_off);
      ctx->lpVtbl->VSSetShader(ctx, vs4, NULL, 0);
      ctx->lpVtbl->GSSetShader(ctx, gs, NULL, 0);
      ctx->lpVtbl->DrawAuto(ctx);
      ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
      ok = gs_check(k, "gs_drawauto", r, sizeof(r) / sizeof(r[0])) && ok;
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "gs_drawauto");
   FL_REL(sob);
   FL_REL(vb);
   FL_REL(lay4);
   FL_REL(vs4);
   FL_REL(gs);
   FL_REL(sogs);
}

/* gs_big：一帧 32 次大绘制（每次 60000 顶点 = 20000 个三角形的三角形列表，GS 用
 * gs_cull 的动态拓扑），累计顶点输出约 32 x 1.9 MiB = 61 MiB + 索引约 7.5 MiB，超过
 * 每批 64 MiB 的 heap，驱动必须在一帧中途交掉批次换新批。每次绘制先把右半个屏幕画成
 * palette[i % 8] 的大三角形，再在左列画一条自己颜色的 1 像素标记（x = 0 列、y 依 i
 * 错开）。若中途换批次把某次绘制静默丢掉，它的标记会留着上一条的颜色；右半最终的
 * 颜色必须是最后一次绘制的 palette[31 % 8] */
#define GS_BIG_DRAWS 32
#define GS_BIG_VERTS 60000
static void
test_gs_big(gskit_t *k)
{
   static const unsigned char pal[8][4] = {
      { 255, 0, 0, 255 }, { 0, 255, 0, 255 }, { 0, 0, 255, 255 }, { 255, 255, 0, 255 },
      { 255, 0, 255, 255 }, { 0, 255, 255, 255 }, { 255, 128, 0, 255 }, { 128, 0, 255, 255 },
   };
   float *v = malloc((size_t)GS_BIG_DRAWS * GS_BIG_VERTS * 6 * sizeof(float));
   step_begin("gs_big");
   int rc = k->ready;
   int ok = v != NULL;
   ID3D11GeometryShader *gs = NULL;
   ID3D11Buffer *vb = NULL;
   if (ok) {
      float *p = v;
      for (unsigned d = 0; d < GS_BIG_DRAWS; d++) {
         for (unsigned t = 0; t < GS_BIG_VERTS / 3; t++) {
            /* 右斜半屏的大三角形：NDC (0,-1) (1,-1) (0,1)，每顶点同一色。三角形
             * 列表要 3 的倍数个顶点：每 3 个顶点一个三角形，共 20000 个 */
            p = gs_put(p, 0.0f, -1.0f, pal[d & 7]);
            p = gs_put(p, 1.0f, -1.0f, pal[d & 7]);
            p = gs_put(p, 0.0f, 1.0f, pal[d & 7]);
         }
      }
      rc = gs_create(k, HLSL_GS_CULL, "gs_cull", NULL, 0, 0, &gs);
      ok = rc > 0;
   }
   if (ok) {
      D3D11_BUFFER_DESC bd;
      memset(&bd, 0, sizeof(bd));
      bd.ByteWidth = GS_BIG_DRAWS * GS_BIG_VERTS * 24u;
      bd.Usage = D3D11_USAGE_IMMUTABLE;
      bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
      D3D11_SUBRESOURCE_DATA init = { v, 0, 0 };
      HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, &vb);
      if (FAILED(hr) || vb == NULL) {
         printf("\n    GS CreateBuffer(vertex buffer, %u B) failed: hr=0x%08lx", bd.ByteWidth, (unsigned long)hr);
         ok = 0;
      }
   }
   free(v);
   if (ok) {
      const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)GS_RT, (float)GS_RT, 0.0f, 1.0f };
      ID3D11DeviceContext *ctx = k->ctx;
      ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
      ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &k->rtv, NULL);
      ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
      ctx->lpVtbl->RSSetState(ctx, k->rs);
      ctx->lpVtbl->IASetInputLayout(ctx, k->layout);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->VSSetShader(ctx, k->vs, NULL, 0);
      ctx->lpVtbl->GSSetShader(ctx, gs, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, k->ps, NULL, 0);
      for (unsigned d = 0; d < GS_BIG_DRAWS; d++) {
         UINT stride = 24, off = d * GS_BIG_VERTS * 24u, moff = 0;
         float my = -0.95f + (float)d * (1.9f / (float)(GS_BIG_DRAWS - 1));
         float m[6 * 6], *mp = m;
         /* 左列 1 像素宽的标记：NDC x -1..-0.95，本绘制独有颜色 */
         mp = gs_put(mp, -1.0f, my, pal[d & 7]);
         mp = gs_put(mp, -0.95f, my, pal[d & 7]);
         mp = gs_put(mp, -1.0f, my + 0.05f, pal[d & 7]);
         mp = gs_put(mp, -0.95f, my, pal[d & 7]);
         mp = gs_put(mp, -0.95f, my + 0.05f, pal[d & 7]);
         gs_put(mp, -1.0f, my + 0.05f, pal[d & 7]);
         D3D11_SUBRESOURCE_DATA init = { m, 0, 0 };
         D3D11_BUFFER_DESC bd;
         ID3D11Buffer *mb = NULL;
         memset(&bd, 0, sizeof(bd));
         bd.ByteWidth = sizeof(m);
         bd.Usage = D3D11_USAGE_IMMUTABLE;
         bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
         HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, &mb);
         if (FAILED(hr) || mb == NULL) {
            printf("\n    GS CreateBuffer(marker, 144 B) failed: hr=0x%08lx", (unsigned long)hr);
            ok = 0;
            break;
         }
         ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
         ctx->lpVtbl->Draw(ctx, GS_BIG_VERTS, 0);
         ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &mb, &stride, &moff);
         ctx->lpVtbl->Draw(ctx, 6, 0);
         mb->lpVtbl->Release(mb);
      }
      ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
   }
   if (ok) {
      /* 逐标记核对左列每个像素（y = (1 - my) / 2 * 64，标记 0.05 NDC ≈ 1.6 像素高）；
       * 右斜半屏取三角形内部的固定点核对，最终必须是最后一次绘制的颜色 */
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(k->dev, k->ctx, k->rt, &w, &h);
      ok = img != NULL;
      for (unsigned d = 0; d < GS_BIG_DRAWS && ok; d++) {
         float my = -0.95f + (float)d * (1.9f / (float)(GS_BIG_DRAWS - 1));
         unsigned py = (unsigned)((1.0f - my) * 32.0f - 0.5f);
         const unsigned char *g = img + ((size_t)py * w + 1) * 4;
         for (int ch = 0; ch < 4 && ok; ch++) {
            int dd = (int)g[ch] - (int)pal[d & 7][ch];
            if (dd < -(int)GS_TOL || dd > (int)GS_TOL) {
               printf("\n    GS gs_big: marker %u px(1,%u) got %u,%u,%u,%u want %u,%u,%u,%u", d, py, g[0], g[1],
                      g[2], g[3], pal[d & 7][0], pal[d & 7][1], pal[d & 7][2], pal[d & 7][3]);
               ok = 0;
            }
         }
      }
      for (unsigned y = 40; y < 64 && ok; y += 23) {
         for (unsigned x = 36; x < 40 && ok; x++) {
            const unsigned char *g = img + ((size_t)y * w + x) * 4;
            for (int ch = 0; ch < 4 && ok; ch++) {
               int dd = (int)g[ch] - (int)pal[(GS_BIG_DRAWS - 1) & 7][ch];
               if (dd < -(int)GS_TOL || dd > (int)GS_TOL) {
                  printf("\n    GS gs_big: px(%u,%u) got %u,%u,%u,%u want last-draw color", x, y, g[0], g[1], g[2],
                         g[3]);
                  ok = 0;
               }
            }
         }
      }
      if (ok) {
         printf("\n    GS gs_big: %u markers + last-draw color match (32 x %u vertices, heap must switch mid-frame)",
                (unsigned)GS_BIG_DRAWS, (unsigned)GS_BIG_VERTS);
      }
      free(img);
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "gs_big");
   FL_REL(vb);
   FL_REL(gs);
}

static void
test_gs_adjacency(gskit_t *k)
{
   /* 两个 TRIANGLELIST_ADJ 图元（12 个顶点）：图元 0 在上半、1 在下半；图元本身（v0/v2/v4）在左、邻接顶点（v1/v3/v5）
    * 组成的三角形在右，都是直角在左下、直角边 0.8（NDC）。颜色：0 本身红、0 邻接绿、1 本身蓝、1 邻接黄 */
   static const gs_rect_t r[] = {
      { 5, 21, 11, 27, GS_R },  { 37, 21, 43, 27, GS_G },  { 5, 53, 11, 59, GS_B },   { 37, 53, 43, 59, GS_Y },
      { 29, 0, 35, 64, GS_K },  { 0, 29, 64, 35, GS_K },   { 22, 5, 28, 11, GS_K },   { 54, 5, 60, 11, GS_K },
      { 22, 37, 28, 43, GS_K }, { 54, 37, 60, 43, GS_K },
   };
   float v[12 * 6], *p = v;
   for (unsigned prim = 0; prim < 2; prim++) {
      float yb = prim == 0 ? 0.1f : -0.9f;
      const unsigned char *cm = prim == 0 ? gs_red : gs_blue, *ca = prim == 0 ? gs_green : gs_yellow;
      p = gs_put(p, -0.9f, yb, cm);        /* v0 */
      p = gs_put(p, 0.1f, yb, ca);         /* v1 */
      p = gs_put(p, -0.1f, yb, cm);        /* v2 */
      p = gs_put(p, 0.9f, yb, ca);         /* v3 */
      p = gs_put(p, -0.9f, yb + 0.8f, cm); /* v4 */
      p = gs_put(p, 0.1f, yb + 0.8f, ca);  /* v5 */
   }
   gs_item(k, "gs_adjacency", HLSL_GS_ADJ, "gs_adj", NULL, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST_ADJ, v, 12, r,
           sizeof(r) / sizeof(r[0]));
}

/* gs_adj_nogs：仅有 VS 和 PS 的 TRIANGLELIST_ADJ，顶点与 gs_adjacency 相同——
 * 图元本身（v0/v2/v4）的两个三角形在左、邻接顶点（v1/v3/v5）组成的三角形在右。没有 GS 时驱动
 * 要丢掉邻接顶点：左侧两个三角形必须画出，右侧邻接三角形与中间十字必须保持清屏色。 */
static void
test_gs_adj_nogs(gskit_t *k)
{
   static const gs_rect_t r[] = {
      { 5, 21, 11, 27, GS_R },  { 5, 53, 11, 59, GS_B },
      { 37, 21, 43, 27, GS_K }, { 37, 53, 43, 59, GS_K },
      { 29, 0, 35, 64, GS_K },  { 0, 29, 64, 35, GS_K },
      { 22, 5, 28, 11, GS_K },  { 54, 5, 60, 11, GS_K },
      { 22, 37, 28, 43, GS_K }, { 54, 37, 60, 43, GS_K },
   };
   float v[12 * 6], *p = v;
   ID3D11Buffer *vb = NULL;
   int ok;

   step_begin("gs_adj_nogs");
   for (unsigned prim = 0; prim < 2; prim++) {
      float yb = prim == 0 ? 0.1f : -0.9f;
      const unsigned char *cm = prim == 0 ? gs_red : gs_blue, *ca = prim == 0 ? gs_green : gs_yellow;
      p = gs_put(p, -0.9f, yb, cm);        /* v0 图元 */
      p = gs_put(p, 0.1f, yb, ca);         /* v1 邻接 */
      p = gs_put(p, -0.1f, yb, cm);        /* v2 图元 */
      p = gs_put(p, 0.9f, yb, ca);         /* v3 邻接 */
      p = gs_put(p, -0.9f, yb + 0.8f, cm); /* v4 图元 */
      p = gs_put(p, 0.1f, yb + 0.8f, ca);  /* v5 邻接 */
   }
   ok = k->ready > 0 && gs_vb(k, v, 12, &vb);
   if (ok) {
      gs_draw(k, NULL, NULL, vb, 12, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST_ADJ);
      ok = gs_check(k, "gs_adj_nogs", r, sizeof(r) / sizeof(r[0]));
   }
   if (k->ready != 0) {
      printf("\n");
   }
   fl_count(k->ready, ok, "gs_adj_nogs");
   FL_REL(vb);
}

/* gs_adj_strip_restart：带索引的 D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP_ADJ，索引中间有
 * 一个切断索引（16 位 0xFFFF）。每条条带 2 个图元，
 * 索引 8 个 = 图元顶点 4 个（偶数位，leading vertex 0、2、4、6）+ 邻接顶点 4 个（奇数位）。
 * 图元顶点：段 A（红）x -0.9..-0.1、段 B（蓝）x 0.1..0.9，y 都是 -0.5..0.5；邻接顶点放在屏幕顶部的带里。
 * GS 只输出图元本身（v0/v2/v4）。判据：两个四边形各自填满、中间 x 30..34 的切断空隙是空的、顶部带
 *（放邻接顶点的地方）与四周也是空的——两段连成一条带、整次跳过、或把邻接顶点当图元顶点都会读回不符。 */
static void
test_gs_adj_strip_restart(gskit_t *k)
{
   static const gs_rect_t r[] = {
      { 5, 18, 27, 46, GS_R }, { 37, 18, 59, 46, GS_B }, { 30, 0, 34, 64, GS_K },
      { 0, 0, 64, 14, GS_K },  { 0, 50, 64, 64, GS_K },  { 0, 0, 2, 64, GS_K }, { 62, 0, 64, 64, GS_K },
   };
   float v[16 * 6], *p = v;
   /* 段 A 的图元顶点 0..3：左下、右下、左上、右上 */
   p = gs_put(p, -0.9f, -0.5f, gs_red);
   p = gs_put(p, -0.1f, -0.5f, gs_red);
   p = gs_put(p, -0.9f, 0.5f, gs_red);
   p = gs_put(p, -0.1f, 0.5f, gs_red);
   /* 段 A 的邻接顶点 4..7：顶部带（y > 0.6），GS 不画它们 */
   p = gs_put(p, -0.9f, 0.65f, gs_green);
   p = gs_put(p, -0.6f, 0.9f, gs_green);
   p = gs_put(p, -0.3f, 0.65f, gs_green);
   p = gs_put(p, 0.0f, 0.9f, gs_green);
   /* 段 B 的图元顶点 8..11 */
   p = gs_put(p, 0.1f, -0.5f, gs_blue);
   p = gs_put(p, 0.9f, -0.5f, gs_blue);
   p = gs_put(p, 0.1f, 0.5f, gs_blue);
   p = gs_put(p, 0.9f, 0.5f, gs_blue);
   /* 段 B 的邻接顶点 12..15 */
   p = gs_put(p, 0.1f, 0.65f, gs_yellow);
   p = gs_put(p, 0.4f, 0.9f, gs_yellow);
   p = gs_put(p, 0.7f, 0.65f, gs_yellow);
   gs_put(p, 0.9f, 0.9f, gs_yellow);
   /* 图元顶点、邻接顶点交替：段 A 8 个索引、切断、段 B 8 个索引 */
   static const uint16_t ib[17] = { 0, 4, 1, 5, 2, 6, 3, 7, 0xFFFFu, 8, 12, 9, 13, 10, 14, 11, 15 };

   step_begin("gs_adj_strip_restart");
   ID3D11GeometryShader *gs = NULL;
   ID3D11Buffer *vb = NULL, *ibuf = NULL;
   int rc = k->ready > 0 ? gs_create(k, HLSL_GS_ADJ_STRIP, "gs_adj_strip", NULL, 0, 0, &gs) : k->ready;
   int ok = rc > 0 && gs_vb(k, v, 16, &vb) && gs_ib(k, ib, sizeof(ib), &ibuf);
   if (ok) {
      const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
      D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)GS_RT, (float)GS_RT, 0.0f, 1.0f };
      UINT stride = 24, off = 0;
      ID3D11DeviceContext *ctx = k->ctx;
      ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
      ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &k->rtv, NULL);
      ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
      ctx->lpVtbl->RSSetState(ctx, k->rs); /* 套件缺省 CULL_NONE：条带奇偶绕向不进判据 */
      ctx->lpVtbl->IASetInputLayout(ctx, k->layout);
      ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
      ctx->lpVtbl->IASetIndexBuffer(ctx, ibuf, DXGI_FORMAT_R16_UINT, 0);
      ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP_ADJ);
      ctx->lpVtbl->VSSetShader(ctx, k->vs, NULL, 0);
      ctx->lpVtbl->GSSetShader(ctx, gs, NULL, 0);
      ctx->lpVtbl->PSSetShader(ctx, k->ps, NULL, 0);
      ctx->lpVtbl->DrawIndexed(ctx, 17, 0, 0);
      ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
      ok = gs_check(k, "gs_adj_strip_restart", r, sizeof(r) / sizeof(r[0]));
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "gs_adj_strip_restart");
   FL_REL(ibuf);
   FL_REL(vb);
   FL_REL(gs);
}

/* gs_streamout / gs_so_vs：CreateGeometryShaderWithStreamOutput（SV_Position + COLOR0，32 B/顶点）+ SO_STATISTICS 查询；
 * 2 个三角形 → 流输出缓冲前 6 个顶点 = GS（或 VS）输出、后面的哨兵不动，查询 written = needed = 2，同一次绘制的光栅化
 * 结果也核对。src == NULL = gs_so_vs：用 VS 字节码建 GS（ANGLE 变换反馈的写法），输出就是 VS 的输出（颜色不换序）；
 * 否则 gs_streamout：GS 把颜色换成 .bgra */
static void
gs_so_item(gskit_t *k, const char *name, const char *src, const char *entry)
{
   step_begin(name);
   static const D3D11_SO_DECLARATION_ENTRY so[2] = { { 0, "SV_Position", 0, 0, 4, 0 }, { 0, "COLOR", 0, 0, 4, 0 } };
   static const unsigned char c0[4] = { 0x10, 0x20, 0x30, 0xFF }, c1[4] = { 0x40, 0x80, 0xC0, 0xFF };
   const int swz = src != NULL;
   gs_rect_t r[] = {
      { 5, 38, 11, 46, { 0x10, 0x20, 0x30, 0xFF } }, { 37, 38, 43, 46, { 0x40, 0x80, 0xC0, 0xFF } },
      { 29, 0, 35, 64, GS_K }, { 0, 0, 64, 14, GS_K }, { 0, 50, 64, 64, GS_K }, { 22, 18, 28, 24, GS_K },
   };
   if (swz) { /* 三角形内的颜色是 .bgra */
      r[0].c[0] = 0x30;
      r[0].c[2] = 0x10;
      r[1].c[0] = 0xC0;
      r[1].c[2] = 0x40;
   }
   const uint32_t sentinel = 0xA5A5A5A5u;
   float v[6 * 6], *p = v;
   for (unsigned t = 0; t < 2; t++) {
      float x0 = t == 0 ? -0.9f : 0.1f;
      const unsigned char *c = t == 0 ? c0 : c1;
      p = gs_put(p, x0, -0.5f, c);
      p = gs_put(p, x0 + 0.8f, -0.5f, c);
      p = gs_put(p, x0, 0.5f, c);
   }
   ID3D11GeometryShader *gs = NULL;
   ID3D11Buffer *vb = NULL, *sob = NULL, *stg = NULL;
   ID3D11Query *q = NULL;
   int rc = k->ready > 0 ? gs_create(k, src, entry, so, 2, 32, &gs) : k->ready;
   int ok = rc > 0 && gs_vb(k, v, 6, &vb);
   if (ok) {
      uint32_t init_words[64]; /* 256 B = 8 个顶点的位置，只写 6 个 */
      for (unsigned i = 0; i < 64; i++) {
         init_words[i] = sentinel;
      }
      D3D11_SUBRESOURCE_DATA init = { init_words, 0, 0 };
      D3D11_BUFFER_DESC bd;
      memset(&bd, 0, sizeof(bd));
      bd.ByteWidth = sizeof(init_words);
      bd.Usage = D3D11_USAGE_DEFAULT;
      bd.BindFlags = D3D11_BIND_STREAM_OUTPUT;
      const char *what = "CreateBuffer(STREAM_OUTPUT, 256 B)";
      HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, &sob);
      if (SUCCEEDED(hr)) {
         bd.Usage = D3D11_USAGE_STAGING;
         bd.BindFlags = 0;
         bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
         what = "CreateBuffer(STAGING, 256 B)";
         hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, NULL, &stg);
      }
      if (SUCCEEDED(hr)) {
         D3D11_QUERY_DESC qd = { D3D11_QUERY_SO_STATISTICS, 0 };
         what = "CreateQuery(SO_STATISTICS)";
         hr = k->dev->lpVtbl->CreateQuery(k->dev, &qd, &q);
      }
      if (FAILED(hr) || q == NULL) {
         printf("\n    GS %s failed: hr=0x%08lx", what, (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      ID3D11DeviceContext *ctx = k->ctx;
      ID3D11Buffer *none = NULL;
      UINT off = 0;
      ctx->lpVtbl->SOSetTargets(ctx, 1, &sob, &off);
      ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)q);
      gs_draw(k, gs, NULL, vb, 6, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)q);
      ctx->lpVtbl->SOSetTargets(ctx, 1, &none, &off);
      ctx->lpVtbl->Flush(ctx);
      D3D11_QUERY_DATA_SO_STATISTICS st;
      memset(&st, 0, sizeof(st));
      HRESULT qr = S_FALSE;
      double t0 = now_ms();
      while ((qr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)q, &st, sizeof(st), 0)) == S_FALSE &&
             now_ms() - t0 < 5000.0) {
         Sleep(1);
      }
      printf("\n    GS %s: SO_STATISTICS hr=0x%08lx written=%llu needed=%llu (want 2 / 2)", name, (unsigned long)qr,
             (unsigned long long)st.NumPrimitivesWritten, (unsigned long long)st.PrimitivesStorageNeeded);
      ok = qr == S_OK && st.NumPrimitivesWritten == 2 && st.PrimitivesStorageNeeded == 2;
      ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)sob);
      D3D11_MAPPED_SUBRESOURCE m;
      memset(&m, 0, sizeof(m));
      HRESULT mr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
      if (FAILED(mr) || m.pData == NULL) {
         printf("\n    GS %s: Map(staging, READ) failed: hr=0x%08lx", name, (unsigned long)mr);
         ok = 0;
      } else {
         const float *f = (const float *)m.pData;
         unsigned bad = 0;
         for (unsigned i = 0; i < 6 && !bad; i++) { /* 每顶点：x, y, 0, 1, 颜色（gs_streamout 为 b, g, r, a） */
            const float *in = v + i * 6;
            const float want[8] = { in[0], in[1], 0.0f, 1.0f, swz ? in[4] : in[2], in[3], swz ? in[2] : in[4], in[5] };
            for (unsigned j = 0; j < 8; j++) {
               float d = f[i * 8 + j] - want[j];
               if (!(d >= -1e-5f && d <= 1e-5f)) { /* NaN 也算不符 */
                  printf("\n    GS %s: vertex %u float %u got %f want %f", name, i, j, f[i * 8 + j], want[j]);
                  bad = 1;
                  break;
               }
            }
         }
         for (unsigned i = 48; i < 64 && !bad; i++) {
            if (((const uint32_t *)m.pData)[i] != sentinel) {
               printf("\n    GS %s: word %u past the 6 vertices = 0x%08x (want sentinel 0x%08x)", name, i,
                      ((const uint32_t *)m.pData)[i], sentinel);
               bad = 1;
            }
         }
         if (!bad) {
            printf("\n    GS %s: 6 vertices x (SV_Position, COLOR0%s) match, tail untouched", name, swz ? ".bgra" : "");
         }
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
         ok = ok && !bad;
      }
      ok = gs_check(k, name, r, sizeof(r) / sizeof(r[0])) && ok;
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, name);
   FL_REL(q);
   FL_REL(stg);
   FL_REL(sob);
   FL_REL(vb);
   FL_REL(gs);
}

/* gs_so_dynamic：输出数量随输入变化的几何着色器加流输出。4 个输入三角形各输出 0～3 个
 * 三角形（数量 = 首顶点 alpha × 4，运行时才知道），每个输出三角形单独成图元：written = 0+1+2+3 = 6 个
 * 图元、18 个顶点 = 576 B。判据：
 *  - 流输出缓冲前 18 个顶点逐个 float 核对（偏移按前面图元累加，写错位置就对不上）；
 *  - 第 18 个顶点之后（第 144 个字起）必须还是哨兵；
 *  - SO_STATISTICS 的 written = needed = 6；
 *  - 同一次绘制的光栅化按 4 列 x 3 行、每格 16x16 像素核对：第 i 列的前 counts[i] 格有图（颜色带列号与
 *    行号），其余格与顶部、底部两条带必须还是清屏色——多输出或少输出都看得出来。 */
static void
test_gs_so_dynamic(gskit_t *k)
{
   static const D3D11_SO_DECLARATION_ENTRY so[2] = { { 0, "SV_Position", 0, 0, 4, 0 }, { 0, "COLOR", 0, 0, 4, 0 } };
   static const uint32_t sentinel = 0xA5A5A5A5u;
   static const unsigned char col_r[4] = { 51, 102, 153, 204 }; /* 第 i 列的红通道 = 0.2 + 0.2 i */
   static const unsigned char counts[4] = { 0, 1, 2, 3 };      /* 第 i 个输入三角形输出几个三角形 */
   static const gs_rect_t bands[2] = { { 0, 0, 64, 8, GS_K }, { 0, 56, 64, 64, GS_K } };
   gs_rect_t r[16];
   float v[12 * 6], want[18][8];
   unsigned nr = 0, nw = 0;

   for (unsigned i = 0; i < 4; i++) {
      float x0 = -1.0f + 0.5f * (float)i, *t = v + i * 3 * 6, *p = t;
      const unsigned char c[4] = { col_r[i], 26, 0, 255 };
      /* 行 0 的格子 y ∈ [0.25, 0.75]：直角在左下、直角边 0.4（12.8 像素） */
      p = gs_put(p, x0 + 0.05f, 0.30f, c);
      p = gs_put(p, x0 + 0.45f, 0.30f, c);
      gs_put(p, x0 + 0.05f, 0.70f, c);
      t[5] = t[11] = t[17] = (float)counts[i] * 0.25f; /* alpha 直接给浮点，不经过 8 位通道 */
      for (unsigned kk = 0; kk < counts[i]; kk++) {
         for (unsigned j = 0; j < 3; j++, nw++) {
            want[nw][0] = t[j * 6 + 0];
            want[nw][1] = t[j * 6 + 1] - 0.5f * (float)kk;
            want[nw][2] = 0.0f;
            want[nw][3] = 1.0f;
            want[nw][4] = t[j * 6 + 2];
            want[nw][5] = t[j * 6 + 3];
            want[nw][6] = (float)(kk + 1) * 0.25f;
            want[nw][7] = 1.0f;
         }
      }
   }
   for (unsigned i = 0; i < 4; i++) {
      for (unsigned kk = 0; kk < 3; kk++) {
         unsigned x = i * 16u, y = 8u + kk * 16u;
         if (kk < counts[i]) { /* 三角形内部靠直角的一小块：该处 x - 1.6 <= y - 1.6（斜边以下） */
            const gs_rect_t q = { (unsigned char)(x + 3u), (unsigned char)(y + 10u), (unsigned char)(x + 9u),
                                  (unsigned char)(y + 14u),
                                  { col_r[i], 26, (unsigned char)((kk + 1u) * 64u), 255 } };
            r[nr++] = q;
         } else { /* 这一格不许有图 */
            const gs_rect_t q = { (unsigned char)(x + 2u), (unsigned char)(y + 2u), (unsigned char)(x + 14u),
                                  (unsigned char)(y + 14u), GS_K };
            r[nr++] = q;
         }
      }
   }
   memcpy(&r[nr], bands, sizeof(bands));
   nr += 2;

   step_begin("gs_so_dynamic");
   ID3D11GeometryShader *gs = NULL;
   ID3D11Buffer *vb = NULL, *sob = NULL, *stg = NULL;
   ID3D11Query *q = NULL;
   int rc = k->ready > 0 ? gs_create(k, HLSL_GS_SO_DYN, "gs_so_dyn", so, 2, 32, &gs) : k->ready;
   int ok = rc > 0 && gs_vb(k, v, 12, &vb);
   if (ok) {
      uint32_t init_words[256]; /* 1024 B = 32 个顶点，仅有前 18 个会被写 */
      for (unsigned i = 0; i < 256; i++) {
         init_words[i] = sentinel;
      }
      D3D11_SUBRESOURCE_DATA init = { init_words, 0, 0 };
      D3D11_BUFFER_DESC bd;
      memset(&bd, 0, sizeof(bd));
      bd.ByteWidth = sizeof(init_words);
      bd.Usage = D3D11_USAGE_DEFAULT;
      bd.BindFlags = D3D11_BIND_STREAM_OUTPUT;
      const char *what = "CreateBuffer(STREAM_OUTPUT, 1024 B)";
      HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, &sob);
      if (SUCCEEDED(hr)) {
         bd.Usage = D3D11_USAGE_STAGING;
         bd.BindFlags = 0;
         bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
         what = "CreateBuffer(STAGING, 1024 B)";
         hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, NULL, &stg);
      }
      if (SUCCEEDED(hr)) {
         D3D11_QUERY_DESC qd = { D3D11_QUERY_SO_STATISTICS, 0 };
         what = "CreateQuery(SO_STATISTICS)";
         hr = k->dev->lpVtbl->CreateQuery(k->dev, &qd, &q);
      }
      if (FAILED(hr) || q == NULL) {
         printf("\n    GS %s failed: hr=0x%08lx", what, (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      ID3D11DeviceContext *ctx = k->ctx;
      ID3D11Buffer *none = NULL;
      UINT off = 0;
      ctx->lpVtbl->SOSetTargets(ctx, 1, &sob, &off);
      ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)q);
      gs_draw(k, gs, NULL, vb, 12, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
      ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)q);
      ctx->lpVtbl->SOSetTargets(ctx, 1, &none, &off);
      ctx->lpVtbl->Flush(ctx);
      D3D11_QUERY_DATA_SO_STATISTICS st;
      memset(&st, 0, sizeof(st));
      HRESULT qr = S_FALSE;
      double t0 = now_ms();
      while ((qr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)q, &st, sizeof(st), 0)) == S_FALSE &&
             now_ms() - t0 < 5000.0) {
         Sleep(1);
      }
      printf("\n    GS gs_so_dynamic: SO_STATISTICS hr=0x%08lx written=%llu needed=%llu (want 6 / 6)",
             (unsigned long)qr, (unsigned long long)st.NumPrimitivesWritten,
             (unsigned long long)st.PrimitivesStorageNeeded);
      ok = qr == S_OK && st.NumPrimitivesWritten == 6 && st.PrimitivesStorageNeeded == 6;
      ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)sob);
      D3D11_MAPPED_SUBRESOURCE m;
      memset(&m, 0, sizeof(m));
      HRESULT mr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
      if (FAILED(mr) || m.pData == NULL) {
         printf("\n    GS gs_so_dynamic: Map(staging, READ) failed: hr=0x%08lx", (unsigned long)mr);
         ok = 0;
      } else {
         const float *f = (const float *)m.pData;
         unsigned bad = nw != 18;
         unsigned bad_vertices = 0;
         /* 每个不符的顶点都打印（最多约 20 个），开发板日志因此能看出从第几个顶点
          * 开始捕获出错。判据不变。 */
         for (unsigned i = 0; i < nw; i++) {
            for (unsigned j = 0; j < 8; j++) {
               float d = f[i * 8 + j] - want[i][j];
               if (!(d >= -1e-5f && d <= 1e-5f)) { /* NaN 也算不符 */
                  if (bad_vertices < 20) {
                     printf("\n    GS gs_so_dynamic: vertex %u float %u got %f want %f", i, j, f[i * 8 + j],
                            want[i][j]);
                  }
                  bad_vertices++;
                  break;
               }
            }
         }
         if (bad_vertices) {
            if (bad_vertices > 20) {
               printf("\n    GS gs_so_dynamic: %u of %u vertices mismatch (%u shown)", bad_vertices, nw, 20);
            } else {
               printf("\n    GS gs_so_dynamic: %u of %u vertices mismatch", bad_vertices, nw);
            }
            /* 读回全错时把 18 个顶点的 8 个 float 各打印一行，判断错值是
             * 整顶点重复（等于别的顶点）还是单个分量、以及错值来自哪个输入图元。判据不变 */
            for (unsigned i = 0; i < nw; i++) {
               printf("\n    GS gs_so_dynamic: dump %2u got %f %f %f %f %f %f %f %f", i, f[i * 8 + 0],
                      f[i * 8 + 1], f[i * 8 + 2], f[i * 8 + 3], f[i * 8 + 4], f[i * 8 + 5], f[i * 8 + 6],
                      f[i * 8 + 7]);
            }
            for (unsigned i = 0; i < nw; i++) {
               printf("\n    GS gs_so_dynamic: dump %2u want %f %f %f %f %f %f %f %f", i, want[i][0],
                      want[i][1], want[i][2], want[i][3], want[i][4], want[i][5], want[i][6], want[i][7]);
            }
            bad = 1;
         }
         for (unsigned i = 144; i < 256 && !bad; i++) { /* 18 个顶点 = 576 B = 144 个字 */
            if (((const uint32_t *)m.pData)[i] != sentinel) {
               printf("\n    GS gs_so_dynamic: word %u past the 18 vertices = 0x%08x (want sentinel 0x%08x)", i,
                      ((const uint32_t *)m.pData)[i], sentinel);
               bad = 1;
            }
         }
         if (!bad) {
            printf("\n    GS gs_so_dynamic: 18 vertices x (SV_Position, COLOR0) match, tail untouched");
         }
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
         ok = ok && !bad;
      }
      ok = gs_check(k, "gs_so_dynamic", r, nr) && ok;
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, "gs_so_dynamic");
   FL_REL(q);
   FL_REL(stg);
   FL_REL(sob);
   FL_REL(vb);
   FL_REL(gs);
}

static void
test_gs_max_output(gskit_t *k)
{
   /* 一个点 → 256 个顶点的带：y 像素 16~48 整条横带（全宽）是青色，上下是空的 */
   static const gs_rect_t r[] = {
      { 0, 16, 64, 48, { 0, 255, 255, 255 } }, { 0, 0, 64, 16, GS_K }, { 0, 48, 64, 64, GS_K },
   };
   float v[6];
   gs_put(v, 0.0f, 0.0f, gs_red);
   gs_item(k, "gs_max_output", HLSL_GS_MAX, "gs_max", "ps_max", D3D11_PRIMITIVE_TOPOLOGY_POINTLIST, v, 1, r,
           sizeof(r) / sizeof(r[0]));
}

/* 公共件：渲染目标、光栅态、vs_gs / ps_gs、输入布局 */
static void
gs_kit(gskit_t *k)
{
   step_begin("gs kit");
   const char *what = "CreateTexture2D(64x64 R8G8B8A8_UNORM RT)";
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = GS_RT;
   td.Height = GS_RT;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   HRESULT hr = k->dev->lpVtbl->CreateTexture2D(k->dev, &td, NULL, &k->rt);
   if (SUCCEEDED(hr)) {
      what = "CreateRenderTargetView";
      hr = k->dev->lpVtbl->CreateRenderTargetView(k->dev, (ID3D11Resource *)k->rt, NULL, &k->rtv);
   }
   if (SUCCEEDED(hr)) {
      D3D11_RASTERIZER_DESC rd;
      memset(&rd, 0, sizeof(rd));
      rd.FillMode = D3D11_FILL_SOLID;
      rd.CullMode = D3D11_CULL_NONE;
      rd.DepthClipEnable = TRUE;
      what = "CreateRasterizerState";
      hr = k->dev->lpVtbl->CreateRasterizerState(k->dev, &rd, &k->rs);
   }
   if (FAILED(hr)) {
      printf("\n    GS kit: %s failed: hr=0x%08lx\n", what, (unsigned long)hr);
      step_fail("resource creation failed");
      k->ready = -1;
      return;
   }
   ID3DBlob *bv = compile_hlsl(HLSL_GS_VS, "vs_gs", "vs_4_0");
   ID3DBlob *bp = bv != NULL ? compile_hlsl(HLSL_GS_PS, "ps_gs", "ps_4_0") : NULL;
   if (bp == NULL) {
      k->ready = 0;
      printf("    GS kit: shader compiler unavailable, items SKIP\n");
   } else {
      static const D3D11_INPUT_ELEMENT_DESC ie[2] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
         { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      };
      const void *vc = bv->lpVtbl->GetBufferPointer(bv);
      SIZE_T vl = bv->lpVtbl->GetBufferSize(bv);
      what = "CreateVertexShader(vs_gs, vs_4_0)";
      hr = k->dev->lpVtbl->CreateVertexShader(k->dev, vc, vl, NULL, &k->vs);
      if (SUCCEEDED(hr)) {
         what = "CreatePixelShader(ps_gs, ps_4_0)";
         hr = k->dev->lpVtbl->CreatePixelShader(k->dev, bp->lpVtbl->GetBufferPointer(bp), bp->lpVtbl->GetBufferSize(bp),
                                                NULL, &k->ps);
      }
      if (SUCCEEDED(hr)) {
         what = "CreateInputLayout(POSITION R32G32_FLOAT + COLOR R32G32B32A32_FLOAT)";
         hr = k->dev->lpVtbl->CreateInputLayout(k->dev, ie, 2, vc, vl, &k->layout);
      }
      k->ready = SUCCEEDED(hr) ? 1 : -1;
      if (FAILED(hr)) {
         printf("\n    GS kit: %s failed: hr=0x%08lx\n", what, (unsigned long)hr);
      }
   }
   FL_REL(bp);
   k->vs_code = bv; /* 留给 gs_so_vs（run_gs 末尾放） */
   if (k->ready < 0) {
      step_fail("kit creation failed (gs items FAIL)");
   } else {
      if (k->ready > 0) {
         printf("\n");
      }
      step_ok();
   }
}

static void
run_gs(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   gskit_t k;
   memset(&k, 0, sizeof(k));
   k.dev = dev;
   k.ctx = ctx;
   gs_kit(&k);
   test_gs_passthru(&k);
   test_gs_point_sprite(&k);
   test_gs_restart(&k);
   test_gs_cull(&k);
   test_gs_primid(&k);
   test_gs_indexed(&k);
   {
      static const uint16_t strip_ib[9] = { 0, 1, 2, 3, 0, 4, 5, 6, 7 };
      test_gs_indexed_strip(&k, "gs_indexed_strip16", strip_ib, sizeof(strip_ib), DXGI_FORMAT_R16_UINT, 0xFFFFu);
      test_gs_indexed_strip(&k, "gs_indexed_strip32", strip_ib, sizeof(strip_ib), DXGI_FORMAT_R32_UINT, 0xFFFFFFFFu);
   }
   test_gs_instanced(&k);
   test_gs_indexed_instanced(&k);
   test_gs_drawauto(&k);
   test_gs_big(&k);
   test_gs_adjacency(&k);
   test_gs_adj_nogs(&k);
   test_gs_adj_strip_restart(&k);
   gs_so_item(&k, "gs_streamout", HLSL_GS_SO, "gs_so");
   gs_so_item(&k, "gs_so_vs", NULL, "vs_gs");
   test_gs_so_dynamic(&k);
   test_gs_max_output(&k);
   ctx->lpVtbl->ClearState(ctx);
   FL_REL(k.vs_code);
   FL_REL(k.layout);
   FL_REL(k.ps);
   FL_REL(k.vs);
   FL_REL(k.rs);
   FL_REL(k.rtv);
   FL_REL(k.rt);
}

/* ---- -so：不带几何着色器的流输出（ANGLE 变换反馈的写法）的组合判据 ---------------------------------------------------
 * 流输出对象一律用 VS 字节码建，声明同 gs_so_vs（SV_Position + COLOR0，32 B/顶点）。流输出缓冲
 * 预先填哨兵，读回逐 float 核对写入的顶点、没写的位置必须还是哨兵；SO_STATISTICS 与 SO_OVERFLOW_PREDICATE 同时查。
 * so_indexed 与 so_strip 是严格判据；另有"写完马上画"三项（流输出缓冲不读回，仅读回
 * 渲染目标）：so_draw_now、so_draw_frames、so_drawauto。 */

/* so_instanced 的 VS：x 加 SV_InstanceID（实例 1 的三角形整体右移 1.0） */
#define HLSL_SO_VS_INST HLSL_GVO                                                                                     \
   "GVO vs_inst(float2 pos : POSITION, float4 col : COLOR, uint iid : SV_InstanceID) { GVO o;\n"                  \
   "  o.p = float4(pos.x + (float)iid, pos.y, 0.0f, 1.0f); o.c = col; return o; }\n"
/* 把流输出缓冲当顶点缓冲画的 VS。输入 = 流输出写的 float4 位置 + float4 颜色（32 B/顶点），y 下移 1.0：流输出那一遍
 * 画在上半屏，这一遍画在下半屏，两遍的像素不重叠（下半屏有图只能来自读回来的流输出数据） */
#define HLSL_SO_VS_BACK HLSL_GVO                                                                                     \
   "GVO vs_back(float4 pos : POSITION, float4 col : COLOR) { GVO o;\n"                                            \
   "  o.p = float4(pos.x, pos.y - 1.0f, pos.z, pos.w); o.c = col; return o; }\n"
/* so_draw_frames 每一步的流输出 VS：读上一步写的流输出缓冲，x 右移 0.45，绿通道加 64/255 */
#define HLSL_SO_VS_STEP HLSL_GVO                                                                                     \
   "GVO vs_step(float4 pos : POSITION, float4 col : COLOR) { GVO o;\n"                                            \
   "  o.p = float4(pos.x + 0.45f, pos.y, pos.z, pos.w); o.c = float4(col.r, col.g + 64.0f / 255.0f, col.b, col.a);\n" \
   "  return o; }\n"

#define SO_SENTINEL 0xA5A5A5A5u
#define SO_MAX_WORDS 96u /* 流输出缓冲最大 384 B = 12 个顶点 */

enum so_kind { SO_OVERFLOW, SO_APPEND, SO_OFFSET, SO_INSTANCED, SO_INDEXED, SO_STRIP, SO_STRIP_CUT };

/* 6 个输入顶点（两个三角形，每顶点颜色不同，用来认顶点）：x, y, r, g, b, a */
static void
so_verts(float v[6 * 6])
{
   float *p = v;
   for (unsigned i = 0; i < 6; i++) {
      const unsigned char c[4] = { (unsigned char)(0x10 * (i + 1)), (unsigned char)(0x80 - 0x10 * i),
                                   (unsigned char)(0x30 + i), 0xFF };
      const float x0 = i < 3 ? -0.9f : 0.1f;
      const unsigned j = i % 3;
      p = gs_put(p, x0 + (j == 1 ? 0.8f : 0.0f), j == 2 ? 0.5f : -0.5f, c);
   }
}

/* so_indexed / so_strip_cut 的顶点缓冲：第 0 个是不该被取到的占位顶点（灰色、原点），后面是 so_verts 的 6 个，
 * 绘制时基准顶点（BaseVertexLocation）给 1，索引 i 取的就是 so_verts 的第 i 个 */
static void
so_verts_based(float v[7 * 6])
{
   static const unsigned char grey[4] = { 0x80, 0x80, 0x80, 0xFF };
   gs_put(v, 0.0f, 0.0f, grey);
   so_verts(v + 6);
}

/* 输入顶点 → 流输出里的 8 个 float（VS 输出 (x + dx, y, 0, 1) 与颜色） */
static void
so_expect(const float *in, float dx, float out[8])
{
   out[0] = in[0] + dx;
   out[1] = in[1];
   out[2] = 0.0f;
   out[3] = 1.0f;
   for (int i = 0; i < 4; i++) {
      out[4 + i] = in[2 + i];
   }
}

static int
so_vertex_eq(const uint32_t *w, const float want[8])
{
   const float *f = (const float *)w;
   for (unsigned j = 0; j < 8; j++) {
      float d = f[j] - want[j];
      if (!(d >= -1e-5f && d <= 1e-5f)) {
         return 0;
      }
   }
   return 1;
}

/* 从第 first 个顶点位置起放了 n 个顶点 want，缓冲其余 nwords 个字都是哨兵；回 1 = 符合 */
static int
so_check(const char *name, const uint32_t *w, unsigned nwords, unsigned first, const float (*want)[8], unsigned n)
{
   for (unsigned i = 0; i < n; i++) {
      if (!so_vertex_eq(w + (first + i) * 8, want[i])) {
         const float *f = (const float *)(w + (first + i) * 8);
         printf("\n    SO %s: vertex slot %u = (%g %g %g %g | %g %g %g %g), want (%g %g %g %g | %g %g %g %g)", name,
                first + i, f[0], f[1], f[2], f[3], f[4], f[5], f[6], f[7], want[i][0], want[i][1], want[i][2], want[i][3],
                want[i][4], want[i][5], want[i][6], want[i][7]);
         return 0;
      }
   }
   for (unsigned i = 0; i < nwords; i++) {
      if ((i < first * 8 || i >= (first + n) * 8) && w[i] != SO_SENTINEL) {
         printf("\n    SO %s: word %u = 0x%08x, want sentinel 0x%08x (written outside the expected vertices)", name, i,
                w[i], SO_SENTINEL);
         return 0;
      }
   }
   return 1;
}

/* 流输出缓冲 bytes 字节（DEFAULT，全填哨兵，不超过 SO_MAX_WORDS 个字）+ 同尺寸 staging + 两个查询 */
static int
so_resources(gskit_t *k, UINT bytes, ID3D11Buffer **sob, ID3D11Buffer **stg, ID3D11Query **qs, ID3D11Query **qo)
{
   uint32_t init_words[SO_MAX_WORDS];
   for (unsigned i = 0; i < SO_MAX_WORDS; i++) {
      init_words[i] = SO_SENTINEL;
   }
   D3D11_SUBRESOURCE_DATA init = { init_words, 0, 0 };
   D3D11_BUFFER_DESC bd;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = bytes;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_STREAM_OUTPUT;
   const char *what = "CreateBuffer(STREAM_OUTPUT)";
   HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, sob);
   if (SUCCEEDED(hr)) {
      bd.Usage = D3D11_USAGE_STAGING;
      bd.BindFlags = 0;
      bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
      what = "CreateBuffer(STAGING)";
      hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, NULL, stg);
   }
   if (SUCCEEDED(hr)) {
      D3D11_QUERY_DESC qd = { D3D11_QUERY_SO_STATISTICS, 0 };
      what = "CreateQuery(SO_STATISTICS)";
      hr = k->dev->lpVtbl->CreateQuery(k->dev, &qd, qs);
   }
   if (SUCCEEDED(hr)) {
      D3D11_QUERY_DESC qd = { D3D11_QUERY_SO_OVERFLOW_PREDICATE, 0 };
      what = "CreateQuery(SO_OVERFLOW_PREDICATE)";
      hr = k->dev->lpVtbl->CreateQuery(k->dev, &qd, qo);
   }
   if (FAILED(hr)) {
      printf("\n    SO %s failed: hr=0x%08lx", what, (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 绑渲染目标、视口、光栅态、输入布局、0 号顶点缓冲（步长 stride、偏移 off）、拓扑、VS / 流输出对象 / PS（不清屏、不画） */
static void
so_bind(gskit_t *k, ID3D11VertexShader *vs, ID3D11InputLayout *layout, ID3D11GeometryShader *gs, ID3D11Buffer *vb,
        UINT stride, UINT off, D3D11_PRIMITIVE_TOPOLOGY topo)
{
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)GS_RT, (float)GS_RT, 0.0f, 1.0f };
   ID3D11DeviceContext *ctx = k->ctx;
   ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &k->rtv, NULL);
   ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
   ctx->lpVtbl->RSSetState(ctx, k->rs);
   ctx->lpVtbl->IASetInputLayout(ctx, layout);
   ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
   ctx->lpVtbl->IASetPrimitiveTopology(ctx, topo);
   ctx->lpVtbl->VSSetShader(ctx, vs, NULL, 0);
   ctx->lpVtbl->GSSetShader(ctx, gs, NULL, 0);
   ctx->lpVtbl->PSSetShader(ctx, k->ps, NULL, 0);
}

/* 输入顶点按 order 排成期望的流输出顶点 */
static void
so_expect_order(const float *v, const unsigned *order, unsigned n, float (*e)[8])
{
   for (unsigned i = 0; i < n; i++) {
      so_expect(v + order[i] * 6, 0.0f, e[i]);
   }
}

/* 一项：建流输出对象（VS 字节码）、按 kind 画、查两个查询、读回缓冲核对 */
static void
so_item(gskit_t *k, const char *name, enum so_kind kind)
{
   static const D3D11_SO_DECLARATION_ENTRY decl[2] = { { 0, "SV_Position", 0, 0, 4, 0 }, { 0, "COLOR", 0, 0, 4, 0 } };
   /* 带索引的两项的索引。so_indexed 从第 1 个索引起取 6 个（第 0 个 9 不该被取到），基准顶点 1，顶点顺序打乱；
    * so_strip_cut 是三角形带，0xFFFF 断开：{0,1,2} 一个三角形，{3,4,5,0} 两个（断开后奇偶从头算） */
   static const uint16_t idx_indexed[7] = { 9, 2, 0, 1, 5, 3, 4 };
   static const uint16_t idx_cut[8] = { 0, 1, 2, 0xFFFF, 3, 4, 5, 0 };
   /* 期望的流输出顶点顺序（so_verts 的下标）。三角形带拆成列表：第 t 个三角形 t 为偶数是 {t, t+1, t+2}，t 为奇数是
    * {t, t+2, t+1}：首顶点（D3D 的引发顶点）不动，后两个换序保持绕向。电脑上 WARP、NVIDIA、Intel 实测都是这个顺序；
    * {t+1, t, t+2} 在三者上都不符 */
   static const unsigned ord_indexed[6] = { 2, 0, 1, 5, 3, 4 };
   static const unsigned ord_strip[6] = { 0, 1, 2, 1, 3, 2 };
   static const unsigned ord_cut[9] = { 0, 1, 2, 3, 4, 5, 4, 0, 5 };
   const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   /* 128 B = 4 个顶点：放得下 1 个三角形；so_strip_cut 3 个三角形 = 288 B，用 384 B */
   const UINT bytes = kind == SO_OVERFLOW ? 128u : kind == SO_STRIP_CUT ? 384u : 256u;
   const unsigned nwords = bytes / 4u;
   const int based = kind == SO_INDEXED || kind == SO_STRIP_CUT;
   step_begin(name);

   float v[6 * 6], vb7[7 * 6];
   so_verts(v);
   so_verts_based(vb7);
   ID3D11GeometryShader *gs = NULL;
   ID3D11Buffer *vb = NULL, *ib = NULL, *sob = NULL, *stg = NULL;
   ID3D11Query *qs = NULL, *qo = NULL;
   ID3D11VertexShader *vs = k->vs;
   ID3D11InputLayout *layout = k->layout;
   ID3D11VertexShader *vs_inst = NULL;
   ID3D11InputLayout *layout_inst = NULL;
   ID3DBlob *inst_code = NULL;
   int rc = k->ready;
   if (rc > 0 && kind == SO_INSTANCED) {
      inst_code = compile_hlsl(HLSL_SO_VS_INST, "vs_inst", "vs_4_0");
      if (inst_code == NULL) {
         rc = 0;
      } else {
         static const D3D11_INPUT_ELEMENT_DESC ie[2] = {
            { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
            { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
         };
         const void *c = inst_code->lpVtbl->GetBufferPointer(inst_code);
         SIZE_T l = inst_code->lpVtbl->GetBufferSize(inst_code);
         HRESULT hr = k->dev->lpVtbl->CreateVertexShader(k->dev, c, l, NULL, &vs_inst);
         if (SUCCEEDED(hr)) {
            hr = k->dev->lpVtbl->CreateInputLayout(k->dev, ie, 2, c, l, &layout_inst);
         }
         if (FAILED(hr)) {
            printf("\n    SO %s: CreateVertexShader / CreateInputLayout(vs_inst) failed: hr=0x%08lx", name,
                   (unsigned long)hr);
            rc = -1;
         }
         vs = vs_inst;
         layout = layout_inst;
      }
   }
   if (rc > 0) {
      ID3DBlob *code = kind == SO_INSTANCED ? inst_code : k->vs_code;
      UINT stride = 32;
      HRESULT hr = k->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(
         k->dev, code->lpVtbl->GetBufferPointer(code), code->lpVtbl->GetBufferSize(code), decl, 2, &stride, 1, 0, NULL,
         &gs);
      if (FAILED(hr) || gs == NULL) {
         printf("\n    SO %s: CreateGeometryShaderWithStreamOutput(vs bytecode) failed: hr=0x%08lx", name,
                (unsigned long)hr);
         rc = -1;
      }
   }
   int ok = rc > 0 && gs_vb(k, based ? vb7 : v, based ? 7u : 6u, &vb) && so_resources(k, bytes, &sob, &stg, &qs, &qo);
   if (ok && based) {
      D3D11_BUFFER_DESC bd;
      memset(&bd, 0, sizeof(bd));
      bd.ByteWidth = kind == SO_INDEXED ? sizeof(idx_indexed) : sizeof(idx_cut);
      bd.Usage = D3D11_USAGE_IMMUTABLE;
      bd.BindFlags = D3D11_BIND_INDEX_BUFFER;
      D3D11_SUBRESOURCE_DATA init = { kind == SO_INDEXED ? (const void *)idx_indexed : (const void *)idx_cut, 0, 0 };
      HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, &ib);
      if (FAILED(hr)) {
         printf("\n    SO %s: CreateBuffer(index buffer) failed: hr=0x%08lx", name, (unsigned long)hr);
         ok = 0;
      }
   }
   if (ok) {
      ID3D11DeviceContext *ctx = k->ctx;
      ID3D11Buffer *none = NULL;
      UINT off = kind == SO_OFFSET ? 64u : 0u, keep = (UINT)-1, zero = 0;
      const D3D11_PRIMITIVE_TOPOLOGY topo = kind == SO_STRIP || kind == SO_STRIP_CUT
                                               ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP
                                               : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
      ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
      ctx->lpVtbl->SOSetTargets(ctx, 1, &sob, &off);
      ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)qs);
      ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)qo);
      so_bind(k, vs, layout, gs, vb, 24, 0, topo);
      switch (kind) {
      case SO_APPEND: /* 两次绘制之间重绑（偏移 -1 = 接着写）并清一次屏 */
         ctx->lpVtbl->Draw(ctx, 3, 0);
         ctx->lpVtbl->SOSetTargets(ctx, 1, &sob, &keep);
         ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
         ctx->lpVtbl->Draw(ctx, 3, 3);
         break;
      case SO_INSTANCED:
         ctx->lpVtbl->DrawInstanced(ctx, 3, 2, 0, 0);
         break;
      case SO_INDEXED: /* 6 个索引从第 1 个起，基准顶点 1 */
         ctx->lpVtbl->IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R16_UINT, 0);
         ctx->lpVtbl->DrawIndexed(ctx, 6, 1, 1);
         break;
      case SO_STRIP_CUT: /* 8 个索引（含一个 0xFFFF），基准顶点 1 */
         ctx->lpVtbl->IASetIndexBuffer(ctx, ib, DXGI_FORMAT_R16_UINT, 0);
         ctx->lpVtbl->DrawIndexed(ctx, 8, 0, 1);
         break;
      case SO_STRIP:
         ctx->lpVtbl->Draw(ctx, 4, 0);
         break;
      default:
         ctx->lpVtbl->Draw(ctx, 6, 0);
         break;
      }
      ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)qo);
      ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)qs);
      ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
      ctx->lpVtbl->SOSetTargets(ctx, 1, &none, &zero);
      ctx->lpVtbl->Flush(ctx);

      D3D11_QUERY_DATA_SO_STATISTICS st;
      BOOL ovf = FALSE;
      memset(&st, 0, sizeof(st));
      HRESULT qr = S_FALSE, qr2 = S_FALSE;
      double t0 = now_ms();
      while ((qr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)qs, &st, sizeof(st), 0)) == S_FALSE &&
             now_ms() - t0 < 5000.0) {
         Sleep(1);
      }
      while ((qr2 = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)qo, &ovf, sizeof(ovf), 0)) == S_FALSE &&
             now_ms() - t0 < 5000.0) {
         Sleep(1);
      }
      const unsigned long long written = st.NumPrimitivesWritten, needed = st.PrimitivesStorageNeeded;
      printf("\n    SO %s: SO_STATISTICS hr=0x%08lx written=%llu needed=%llu, SO_OVERFLOW_PREDICATE hr=0x%08lx %s", name,
             (unsigned long)qr, written, needed, (unsigned long)qr2, ovf ? "TRUE" : "FALSE");
      ok = qr == S_OK && qr2 == S_OK;

      uint32_t w[SO_MAX_WORDS];
      memset(w, 0, sizeof(w));
      ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)sob);
      D3D11_MAPPED_SUBRESOURCE m;
      memset(&m, 0, sizeof(m));
      HRESULT mr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
      if (FAILED(mr) || m.pData == NULL) {
         printf("\n    SO %s: Map(staging, READ) failed: hr=0x%08lx", name, (unsigned long)mr);
         ok = 0;
      } else {
         memcpy(w, m.pData, nwords * 4u);
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
      }

      float e[9][8];
      if (ok) {
         switch (kind) {
         case SO_OVERFLOW: /* 只放得下第一个三角形：written 1、needed 2、溢出；第 4 个顶点位置不动 */
            for (unsigned i = 0; i < 3; i++) {
               so_expect(v + i * 6, 0.0f, e[i]);
            }
            ok = written == 1 && needed == 2 && ovf && so_check(name, w, nwords, 0, (const float (*)[8])e, 3);
            break;
         case SO_INSTANCED: /* 实例 0 的三个顶点，再是实例 1 的（x + 1） */
            for (unsigned i = 0; i < 6; i++) {
               so_expect(v + (i % 3) * 6, i < 3 ? 0.0f : 1.0f, e[i]);
            }
            ok = written == 2 && needed == 2 && !ovf && so_check(name, w, nwords, 0, (const float (*)[8])e, 6);
            break;
         case SO_INDEXED: /* 严格：按索引取顶点（含起始索引、基准顶点），顺序同索引 */
         case SO_STRIP:   /* 严格：带拆成列表，奇数三角形换序 */
         case SO_STRIP_CUT: { /* 带 + 图元重启，3 个三角形 */
            const unsigned *ord = kind == SO_INDEXED ? ord_indexed : kind == SO_STRIP ? ord_strip : ord_cut;
            const unsigned nv = kind == SO_STRIP_CUT ? 9u : 6u;
            so_expect_order(v, ord, nv, e);
            if (written != nv / 3 || needed != nv / 3 || ovf) {
               printf("\n    SO %s: want written = needed = %u and no overflow", name, nv / 3);
               ok = 0;
            } else {
               ok = so_check(name, w, nwords, 0, (const float (*)[8])e, nv);
            }
            break;
         }
         default: /* SO_APPEND / SO_OFFSET：两个三角形依次写进去；OFFSET 从第 64 字节（第 2 个顶点位置）起 */
            for (unsigned i = 0; i < 6; i++) {
               so_expect(v + i * 6, 0.0f, e[i]);
            }
            ok = written == 2 && needed == 2 && !ovf &&
                 so_check(name, w, nwords, kind == SO_OFFSET ? 2u : 0u, (const float (*)[8])e, 6);
            break;
         }
      }
      if (ok) {
         printf("\n    SO %s: buffer contents and queries match", name);
      }
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, name);
   FL_REL(qo);
   FL_REL(qs);
   FL_REL(stg);
   FL_REL(sob);
   FL_REL(ib);
   FL_REL(vb);
   FL_REL(gs);
   FL_REL(layout_inst);
   FL_REL(vs_inst);
   FL_REL(inst_code);
}

/* ---- "写完马上画"三项：流输出之后同一帧把缓冲当顶点缓冲画（中间不读回流输出缓冲），仅读回渲染目标。
 * 流输出那一遍（vs_gs / vs_step）画在上半屏，读回来画的一遍（vs_back，y - 1）在下半屏；下半屏的三角形只能来自读到的新数据：
 * 读到哨兵（0xA5A5A5A5 = -2.9e-16，w 为负）时什么也画不出，读到旧数据时位置 / 颜色不对。 */

typedef struct {
   ID3D11VertexShader *vs_back, *vs_step;
   ID3D11InputLayout *layout4;            /* POSITION / COLOR 都是 R32G32B32A32_FLOAT，偏移 0 / 16，32 B/顶点 */
   ID3D11GeometryShader *gs_vs, *gs_step; /* 流输出对象：vs_gs / vs_step 的字节码建 */
} soback_t;

/* 1 = 好；0 = 没编译器（SKIP）；-1 = Create* 失败（打 hr） */
static int
so_back_kit(gskit_t *k, const char *name, soback_t *s, int need_step)
{
   static const D3D11_INPUT_ELEMENT_DESC ie[2] = {
      { "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_VERTEX_DATA, 0 },
   };
   static const D3D11_SO_DECLARATION_ENTRY decl[2] = { { 0, "SV_Position", 0, 0, 4, 0 }, { 0, "COLOR", 0, 0, 4, 0 } };
   memset(s, 0, sizeof(*s));
   if (k->ready <= 0) {
      return k->ready;
   }
   ID3DBlob *bb = compile_hlsl(HLSL_SO_VS_BACK, "vs_back", "vs_4_0");
   ID3DBlob *bs = bb != NULL && need_step ? compile_hlsl(HLSL_SO_VS_STEP, "vs_step", "vs_4_0") : NULL;
   if (bb == NULL || (need_step && bs == NULL)) {
      FL_REL(bb);
      FL_REL(bs);
      return 0;
   }
   UINT stride = 32;
   const char *what = "CreateVertexShader(vs_back)";
   HRESULT hr = k->dev->lpVtbl->CreateVertexShader(k->dev, bb->lpVtbl->GetBufferPointer(bb), bb->lpVtbl->GetBufferSize(bb),
                                                   NULL, &s->vs_back);
   if (SUCCEEDED(hr)) {
      what = "CreateInputLayout(POSITION + COLOR R32G32B32A32_FLOAT, 32 B)";
      hr = k->dev->lpVtbl->CreateInputLayout(k->dev, ie, 2, bb->lpVtbl->GetBufferPointer(bb),
                                             bb->lpVtbl->GetBufferSize(bb), &s->layout4);
   }
   if (SUCCEEDED(hr)) {
      what = "CreateGeometryShaderWithStreamOutput(vs_gs bytecode)";
      hr = k->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(
         k->dev, k->vs_code->lpVtbl->GetBufferPointer(k->vs_code), k->vs_code->lpVtbl->GetBufferSize(k->vs_code), decl,
         2, &stride, 1, 0, NULL, &s->gs_vs);
   }
   if (SUCCEEDED(hr) && need_step) {
      what = "CreateVertexShader(vs_step)";
      hr = k->dev->lpVtbl->CreateVertexShader(k->dev, bs->lpVtbl->GetBufferPointer(bs), bs->lpVtbl->GetBufferSize(bs),
                                              NULL, &s->vs_step);
   }
   if (SUCCEEDED(hr) && need_step) {
      what = "CreateGeometryShaderWithStreamOutput(vs_step bytecode)";
      hr = k->dev->lpVtbl->CreateGeometryShaderWithStreamOutput(k->dev, bs->lpVtbl->GetBufferPointer(bs),
                                                                bs->lpVtbl->GetBufferSize(bs), decl, 2, &stride, 1, 0,
                                                                NULL, &s->gs_step);
   }
   FL_REL(bb);
   FL_REL(bs);
   if (FAILED(hr)) {
      printf("\n    SO %s: %s failed: hr=0x%08lx", name, what, (unsigned long)hr);
      return -1;
   }
   return 1;
}

static void
so_back_free(soback_t *s)
{
   FL_REL(s->gs_step);
   FL_REL(s->gs_vs);
   FL_REL(s->layout4);
   FL_REL(s->vs_step);
   FL_REL(s->vs_back);
}

/* 既能流输出又能当顶点缓冲的 DEFAULT 缓冲（bytes 不超过 SO_MAX_WORDS 个字），init 为 NULL 时全填哨兵 */
static int
so_vbuf(gskit_t *k, const char *name, UINT bytes, const uint32_t *init, ID3D11Buffer **b)
{
   uint32_t words[SO_MAX_WORDS];
   for (unsigned i = 0; i < SO_MAX_WORDS; i++) {
      words[i] = init != NULL ? init[i] : SO_SENTINEL;
   }
   D3D11_SUBRESOURCE_DATA sd = { words, 0, 0 };
   D3D11_BUFFER_DESC bd;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = bytes;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_STREAM_OUTPUT | D3D11_BIND_VERTEX_BUFFER;
   *b = NULL;
   HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &sd, b);
   if (FAILED(hr) || *b == NULL) {
      printf("\n    SO %s: CreateBuffer(STREAM_OUTPUT | VERTEX_BUFFER, %u B) failed: hr=0x%08lx", name, bytes,
             (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* 流输出一遍（三角形列表）：dst 从字节偏移 off 起写（(UINT)-1 = 接着上次写），src 是 0 号顶点缓冲（步长 stride）；
 * 画完解绑流输出对象和流输出目标 */
static void
so_pass(gskit_t *k, ID3D11VertexShader *vs, ID3D11InputLayout *layout, ID3D11GeometryShader *gs, ID3D11Buffer *src,
        UINT stride, ID3D11Buffer *dst, UINT off, UINT nverts, UINT first)
{
   ID3D11DeviceContext *ctx = k->ctx;
   ID3D11Buffer *none = NULL;
   UINT zero = 0;
   ctx->lpVtbl->SOSetTargets(ctx, 1, &dst, &off);
   so_bind(k, vs, layout, gs, src, stride, 0, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   ctx->lpVtbl->Draw(ctx, nverts, first);
   ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
   ctx->lpVtbl->SOSetTargets(ctx, 1, &none, &zero);
}

/* 把流输出缓冲 b 绑成 0 号顶点缓冲（32 B/顶点，字节偏移 off）用 vs_back 画：autodraw = DrawAuto，否则 Draw(nverts, 0) */
static void
so_draw_back(gskit_t *k, const soback_t *s, ID3D11Buffer *b, UINT off, int autodraw, UINT nverts)
{
   ID3D11DeviceContext *ctx = k->ctx;
   so_bind(k, s->vs_back, s->layout4, NULL, b, 32, off, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   if (autodraw) {
      ctx->lpVtbl->DrawAuto(ctx);
   } else {
      ctx->lpVtbl->Draw(ctx, nverts, 0);
   }
}

/* so_draw_now / so_drawauto 的输入：上半屏两个直角三角形（直角在左下，直角边 0.8），T0 在左、T1 在右，各自单色 */
static const unsigned char so_c0[4] = { 0xE0, 0x40, 0x20, 0xFF }, so_c1[4] = { 0x20, 0x60, 0xE0, 0xFF };
static void
so_back_tris(float v[6 * 6])
{
   float *p = v;
   for (unsigned t = 0; t < 2; t++) {
      const float x0 = t == 0 ? -0.9f : 0.1f;
      const unsigned char *c = t == 0 ? so_c0 : so_c1;
      p = gs_put(p, x0, 0.1f, c);
      p = gs_put(p, x0 + 0.8f, 0.1f, c);
      p = gs_put(p, x0, 0.9f, c);
   }
}

/* 下半屏的 T0' / T1'（y - 1 之后）：像素 T0' x 3.2~28.8、T1' x 35.2~60.8，y 35.2~60.8，直角在左下 */
#define SO_RECT_T0 5, 50, 11, 58
#define SO_RECT_T1 37, 50, 43, 58
#define SO_RECT_GAPS { 29, 33, 35, 64, GS_K }, { 22, 36, 28, 44, GS_K }, { 54, 36, 60, 44, GS_K }

/* so_draw_now：流输出两个三角形，同一帧接着把流输出缓冲当顶点缓冲画（Draw(6)），只读回渲染目标 */
static void
so_draw_now(gskit_t *k)
{
   const char *name = "so_draw_now";
   static const gs_rect_t r[] = {
      { SO_RECT_T0, { 0xE0, 0x40, 0x20, 0xFF } }, { SO_RECT_T1, { 0x20, 0x60, 0xE0, 0xFF } }, SO_RECT_GAPS,
   };
   const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   step_begin(name);
   float v[6 * 6];
   so_back_tris(v);
   soback_t s;
   ID3D11Buffer *vb = NULL, *sob = NULL;
   int rc = so_back_kit(k, name, &s, 0);
   int ok = rc > 0 && gs_vb(k, v, 6, &vb) && so_vbuf(k, name, 256, NULL, &sob);
   if (ok) {
      k->ctx->lpVtbl->ClearRenderTargetView(k->ctx, k->rtv, black);
      so_pass(k, k->vs, k->layout, s.gs_vs, vb, 24, sob, 0, 6, 0);
      so_draw_back(k, &s, sob, 0, 0, 6);
      ok = gs_check(k, name, r, sizeof(r) / sizeof(r[0]));
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, name);
   FL_REL(sob);
   FL_REL(vb);
   so_back_free(&s);
}

/* so_draw_frames：连续 3 帧，每帧先把 A、B 两个缓冲重置成哨兵，然后 4 步流输出交替读写（输入 → A、A → B、B → A、A → B，
 * 后三步的输入就是上一步刚写的缓冲），每步之后马上把刚写的缓冲当顶点缓冲画到下半屏；一帧只在最后读回一次渲染目标。
 * 第 s 步的三角形在下半屏右移 0.45 × s（像素 14.4 × s），颜色 (204, 64 × s, 51)。 */
static void
so_draw_frames(gskit_t *k)
{
   const char *name = "so_draw_frames";
   static const unsigned char c[4] = { 204, 0, 51, 255 };
   static const unsigned char xs[4] = { 3, 17, 32, 46 };            /* 第 s 个三角形里的检查块（x 起点，宽 3） */
   static const unsigned char gap[4][2] = { { 12, 16 }, { 26, 30 }, { 41, 44 }, { 55, 64 } }; /* 三角形右边的空隙 */
   const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   gs_rect_t r[8];
   for (unsigned s = 0; s < 4; s++) {
      gs_rect_t *a = &r[2 * s], *g = &r[2 * s + 1];
      a->x0 = xs[s];
      a->x1 = (unsigned char)(xs[s] + 3);
      a->y0 = 52;
      a->y1 = 58;
      a->c[0] = 204;
      a->c[1] = (unsigned char)(64 * s);
      a->c[2] = 51;
      a->c[3] = 255;
      g->x0 = gap[s][0];
      g->x1 = gap[s][1];
      g->y0 = 36;
      g->y1 = 64;
      memset(g->c, 0, sizeof(g->c));
   }
   step_begin(name);
   float v[3 * 6], *p = v;
   p = gs_put(p, -0.95f, 0.15f, c);
   p = gs_put(p, -0.65f, 0.15f, c);
   gs_put(p, -0.95f, 0.85f, c);
   soback_t s;
   ID3D11Buffer *vb = NULL, *ab = NULL, *bb = NULL;
   int rc = so_back_kit(k, name, &s, 1);
   int ok = rc > 0 && gs_vb(k, v, 3, &vb) && so_vbuf(k, name, 256, NULL, &ab) && so_vbuf(k, name, 256, NULL, &bb);
   if (ok) {
      ID3D11DeviceContext *ctx = k->ctx;
      uint32_t sent[64];
      for (unsigned i = 0; i < 64; i++) {
         sent[i] = SO_SENTINEL;
      }
      for (unsigned f = 0; f < 3 && ok; f++) {
         ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)ab, 0, NULL, sent, 0, 0);
         ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)bb, 0, NULL, sent, 0, 0);
         ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
         so_pass(k, k->vs, k->layout, s.gs_vs, vb, 24, ab, 0, 3, 0);
         so_draw_back(k, &s, ab, 0, 0, 3);
         ID3D11Buffer *src = ab, *dst = bb;
         for (unsigned step = 1; step < 4; step++) {
            so_pass(k, s.vs_step, s.layout4, s.gs_step, src, 32, dst, 0, 3, 0);
            so_draw_back(k, &s, dst, 0, 0, 3);
            ID3D11Buffer *t = src;
            src = dst;
            dst = t;
         }
         char item[48];
         snprintf(item, sizeof(item), "%s frame %u", name, f);
         ok = gs_check(k, item, r, 8);
      }
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, name);
   FL_REL(bb);
   FL_REL(ab);
   FL_REL(vb);
   so_back_free(&s);
}

/* so_drawauto 第二遍（顶点缓冲偏移 96 B）T0' 处的判读：清屏色 = 画了 (192 - 96) / 32 = 3 个顶点（WARP、NVIDIA）；绿色 =
 * 画了 192 / 32 = 6 个顶点，读到了预放的 T2（Intel UHD 770）。两种都算过（电脑上的硬件不一致）；T0 的红色 =
 * 偏移没当起点用，算错。 */
static int
so_auto_t0(gskit_t *k, const unsigned char c2[4])
{
   static const unsigned char rr[4] = { SO_RECT_T0 };
   unsigned w = 0, h = 0, n_k = 0, n_g = 0, n = 0;
   unsigned char *img = snap_rgba(k->dev, k->ctx, k->rt, &w, &h);
   if (img == NULL) {
      return 0;
   }
   const unsigned char *bad = NULL;
   unsigned bx = 0, by = 0;
   for (unsigned y = rr[1]; y < rr[3]; y++) {
      for (unsigned x = rr[0]; x < rr[2]; x++) {
         const unsigned char *g = img + ((size_t)y * w + x) * 4;
         int is_k = 1, is_g = 1;
         for (int ch = 0; ch < 4; ch++) {
            int d = (int)g[ch] - (int)c2[ch];
            is_k = is_k && g[ch] <= GS_TOL;
            is_g = is_g && d >= -GS_TOL && d <= GS_TOL;
         }
         n_k += (unsigned)is_k;
         n_g += (unsigned)is_g;
         if (!is_k && !is_g && bad == NULL) {
            bad = g;
            bx = x;
            by = y;
         }
         n++;
      }
   }
   int ok = n_k == n || n_g == n;
   if (n_k == n) {
      printf("\n    SO so_drawauto (IA offset 96): 3 vertices drawn = (filled 192 B - offset 96 B) / 32 B");
   } else if (n_g == n) {
      printf("\n    SO so_drawauto (IA offset 96): 6 vertices drawn = filled 192 B / 32 B (offset not subtracted)");
   } else if (bad != NULL) {
      printf("\n    SO so_drawauto (IA offset 96): px(%u,%u) got %u,%u,%u,%u, want 0,0,0,0 (3 vertices) or %u,%u,%u,%u "
             "(6 vertices)", bx, by, bad[0], bad[1], bad[2], bad[3], c2[0], c2[1], c2[2], c2[3]);
   } else {
      printf("\n    SO so_drawauto (IA offset 96): mixed result (%u clear, %u green of %u px)", n_k, n_g, n);
   }
   free(img);
   return ok;
}

/* so_drawauto：两次流输出（第二次偏移 -1 接着写）共 6 个顶点，同一帧 DrawAuto 画：下半屏 T0'、T1' 都在。再清屏，顶点缓冲
 * 偏移 96 B（3 个顶点）DrawAuto：T1' 必须在、T0 的红色不能出现；缓冲第 6～8 个顶点预先放了 T2（T0 的位置、绿色），
 * T0' 处是清屏色还是绿色见 so_auto_t0。 */
static void
so_drawauto(gskit_t *k)
{
   const char *name = "so_drawauto";
   static const unsigned char c2[4] = { 0x40, 0xC0, 0x40, 0xFF };
   static const gs_rect_t r1[] = {
      { SO_RECT_T0, { 0xE0, 0x40, 0x20, 0xFF } }, { SO_RECT_T1, { 0x20, 0x60, 0xE0, 0xFF } }, SO_RECT_GAPS,
   };
   static const gs_rect_t r2[] = {
      { SO_RECT_T1, { 0x20, 0x60, 0xE0, 0xFF } }, SO_RECT_GAPS,
   };
   const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   step_begin(name);
   float v[6 * 6];
   so_back_tris(v);
   uint32_t init[SO_MAX_WORDS];
   for (unsigned i = 0; i < SO_MAX_WORDS; i++) {
      init[i] = SO_SENTINEL;
   }
   for (unsigned i = 0; i < 3; i++) { /* T2 = T0 的位置（float4）+ 绿色，放在第 6～8 个顶点 */
      float f[8] = { v[i * 6], v[i * 6 + 1], 0.0f, 1.0f, c2[0] / 255.0f, c2[1] / 255.0f, c2[2] / 255.0f, 1.0f };
      memcpy(init + (6 + i) * 8, f, sizeof(f));
   }
   soback_t s;
   ID3D11Buffer *vb = NULL, *sob = NULL;
   int rc = so_back_kit(k, name, &s, 0);
   int ok = rc > 0 && gs_vb(k, v, 6, &vb) && so_vbuf(k, name, 384, init, &sob);
   if (ok) {
      ID3D11DeviceContext *ctx = k->ctx;
      ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
      so_pass(k, k->vs, k->layout, s.gs_vs, vb, 24, sob, 0, 3, 0);
      so_pass(k, k->vs, k->layout, s.gs_vs, vb, 24, sob, (UINT)-1, 3, 3);
      so_draw_back(k, &s, sob, 0, 1, 0);
      ok = gs_check(k, "so_drawauto (IA offset 0)", r1, sizeof(r1) / sizeof(r1[0]));
      ctx->lpVtbl->ClearRenderTargetView(ctx, k->rtv, black);
      so_draw_back(k, &s, sob, 96, 1, 0);
      ok = gs_check(k, "so_drawauto (IA offset 96)", r2, sizeof(r2) / sizeof(r2[0])) && ok;
      ok = so_auto_t0(k, c2) && ok;
   }
   if (rc != 0) {
      printf("\n");
   }
   fl_count(rc, ok, name);
   FL_REL(sob);
   FL_REL(vb);
   so_back_free(&s);
}

static void
run_so(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   gskit_t k;
   memset(&k, 0, sizeof(k));
   k.dev = dev;
   k.ctx = ctx;
   gs_kit(&k);
   so_item(&k, "so_overflow", SO_OVERFLOW);
   so_item(&k, "so_append", SO_APPEND);
   so_item(&k, "so_offset", SO_OFFSET);
   so_item(&k, "so_instanced", SO_INSTANCED);
   so_item(&k, "so_indexed", SO_INDEXED);
   so_item(&k, "so_strip", SO_STRIP);
   so_item(&k, "so_strip_cut", SO_STRIP_CUT);
   so_draw_now(&k);
   so_draw_frames(&k);
   so_drawauto(&k);
   ctx->lpVtbl->ClearState(ctx);
   FL_REL(k.vs_code);
   FL_REL(k.layout);
   FL_REL(k.ps);
   FL_REL(k.vs);
   FL_REL(k.rs);
   FL_REL(k.rtv);
   FL_REL(k.rt);
}

/* ---- -query：查询与谓词判据 -----------------------------------------------------------------------------------------
 * 公共件与 -gs 同形（64x64 R8G8B8A8 目标、CULL_NONE、每顶点 6 个 float），但不建 GS，也不共用
 * gskit_t：两组的步骤行与失败行要各自说得清。覆盖用的几何固定为一个四边形：NDC ±0.5 落在像素边界 16 / 48 上，
 * 覆盖数不随光栅化边缘规则变，就是正中 32x32 = 1024 个像素——遮挡计数的期望值与管线统计的下界都取自它。
 * 每项只打一行：TEST <名> PASS|FAIL <实测值>。 */

#define QRY_PIXELS 1024u /* 32 x 32：正中四边形覆盖的像素数 */
/* 时间戳项的量法：两次时间戳之间画几笔全屏重负载、量几轮、每轮的 GPU 时间要多长。
 * 起量 8 笔，量出的每笔 GPU 时间不够 QRY_TS_TARGET_MS 时按比例放大绘制次数（上限
 * QRY_TS_MAX_DRAWS）再量——GPU 成为慢的一侧，比值才不取决于 CPU 录制那几笔的时间。 */
#define QRY_TS_DRAWS 8u
#define QRY_TS_MAX_DRAWS 256u
#define QRY_TS_TARGET_MS 8.0
#define QRY_TS_PASSES 3u    /* 量三次：单轮可能撞上别的作业或一次调度抖动，取比值最好的一轮判 */
#define QRY_TS_MIN_MS 0.05  /* 时间戳那一段短于 50 us 时不判比例：那一段比 QPC 与提交的噪声还小 */
/* 时间戳项的负载：每个像素跑 1024 次依赖 FMA。GPU 时间由此撑起来（板上一笔约 40 us，远大于一次
 * Draw 的录制时间），与 CPU 录制那几笔的时间分开；[loop] 挡住编译器展开或整段消掉，acc 依赖上一轮的
 * 值所以不成流水线。 */
#define HLSL_TS_PS                                                                                                   \
   HLSL_GVO                                                                                                          \
   "float4 ps_ts(GVO i) : SV_Target {\n"                                                                             \
   "  float acc = i.c.r;\n"                                                                                          \
   "  [loop] for (uint n = 0; n < 1024u; ++n) { acc = acc * 0.9999f + 1.0e-7f; }\n"                                   \
   "  return float4(acc, i.c.g, i.c.b, 1.0f);\n"                                                                     \
   "}\n"

typedef struct {
   ID3D11Device *dev;
   ID3D11DeviceContext *ctx;
   ID3D11Texture2D *rt;
   ID3D11RenderTargetView *rtv;
   ID3D11RasterizerState *rs;
   ID3D11VertexShader *vs;
   ID3D11PixelShader *ps;
   ID3D11PixelShader *ps_ts; /* 时间戳项的全屏重片元（ps_ts）；编不出来时为 NULL，该项不判比值 */
   ID3D11InputLayout *layout;
   int ready; /* 1 = 公共件全好；0 = 没着色器编译器（各项 SKIP）；-1 = 资源 / Create*Shader 失败（各项 FAIL） */
} qkit_t;

/* 一项一行。与 count() 的差别：查询组的判据要一行就能看完（板上按行 grep 的代价最小），所以实测值、期望值和 hr
 * 跟在同一行，不散在前面的明细行里。 */
static void
qtest(int ok, const char *name, const char *fmt, ...)
{
   va_list ap;
   printf("TEST %-16s %s  ", name, ok ? "PASS" : "FAIL");
   va_start(ap, fmt);
   vprintf(fmt, ap);
   va_end(ap);
   printf("\n");
   if (ok) {
      ++g_pass;
   } else {
      ++g_fail;
   }
}

/* 公共件不可用的项：0 = SKIP（没编译器），-1 = FAIL（资源建不出来）。返回 1 = 可以往下运行。都已计过数 */
static int
q_ready(qkit_t *k, const char *name)
{
   if (k->ready > 0) {
      return 1;
   }
   if (k->ready == 0) {
      printf("TEST %-16s SKIP  no d3dcompiler_47.dll (nothing to draw)\n", name);
   } else {
      qtest(0, name, "query kit creation failed (details above)");
   }
   return 0;
}

/* 公共件：渲染目标、光栅态、vs_gs / ps_gs（与 -gs 同一份 HLSL）、输入布局 */
static void
q_kit(qkit_t *k)
{
   step_begin("query kit");
   const char *what = "CreateTexture2D(64x64 R8G8B8A8_UNORM RT)";
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = RT_SIZE;
   td.Height = RT_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   HRESULT hr = k->dev->lpVtbl->CreateTexture2D(k->dev, &td, NULL, &k->rt);
   if (SUCCEEDED(hr)) {
      what = "CreateRenderTargetView";
      hr = k->dev->lpVtbl->CreateRenderTargetView(k->dev, (ID3D11Resource *)k->rt, NULL, &k->rtv);
   }
   if (SUCCEEDED(hr)) {
      D3D11_RASTERIZER_DESC rd;
      memset(&rd, 0, sizeof(rd));
      rd.FillMode = D3D11_FILL_SOLID;
      rd.CullMode = D3D11_CULL_NONE;
      rd.DepthClipEnable = TRUE;
      what = "CreateRasterizerState";
      hr = k->dev->lpVtbl->CreateRasterizerState(k->dev, &rd, &k->rs);
   }
   if (FAILED(hr)) {
      printf("\n    query kit: %s failed: hr=0x%08lx\n", what, (unsigned long)hr);
      step_fail("resource creation failed");
      k->ready = -1;
      return;
   }
   ID3DBlob *bv = compile_hlsl(HLSL_GS_VS, "vs_gs", "vs_4_0");
   ID3DBlob *bp = bv != NULL ? compile_hlsl(HLSL_GS_PS, "ps_gs", "ps_4_0") : NULL;
   if (bp == NULL) {
      k->ready = 0;
      printf("    query kit: shader compiler unavailable, items SKIP\n");
   } else {
      static const D3D11_INPUT_ELEMENT_DESC ie[2] = {
         { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
         { "COLOR", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
      };
      const void *vc = bv->lpVtbl->GetBufferPointer(bv);
      SIZE_T vl = bv->lpVtbl->GetBufferSize(bv);
      what = "CreateVertexShader(vs_gs, vs_4_0)";
      hr = k->dev->lpVtbl->CreateVertexShader(k->dev, vc, vl, NULL, &k->vs);
      if (SUCCEEDED(hr)) {
         what = "CreatePixelShader(ps_gs, ps_4_0)";
         hr = k->dev->lpVtbl->CreatePixelShader(k->dev, bp->lpVtbl->GetBufferPointer(bp),
                                                bp->lpVtbl->GetBufferSize(bp), NULL, &k->ps);
      }
      if (SUCCEEDED(hr)) {
         what = "CreateInputLayout(POSITION R32G32_FLOAT + COLOR R32G32B32A32_FLOAT)";
         hr = k->dev->lpVtbl->CreateInputLayout(k->dev, ie, 2, vc, vl, &k->layout);
      }
      k->ready = SUCCEEDED(hr) ? 1 : -1;
      if (FAILED(hr)) {
         printf("\n    query kit: %s failed: hr=0x%08lx\n", what, (unsigned long)hr);
      } else {
         /* 时间戳项的重片元：只这一项用。编不出来或建不出来时不影响其余项，仅有该项退回轻负载、
          * 不判比值（打印原因）。 */
         ID3DBlob *bt = compile_hlsl(HLSL_TS_PS, "ps_ts", "ps_4_0");
         if (bt != NULL) {
            k->dev->lpVtbl->CreatePixelShader(k->dev, bt->lpVtbl->GetBufferPointer(bt),
                                              bt->lpVtbl->GetBufferSize(bt), NULL, &k->ps_ts);
            FL_REL(bt);
         }
         if (k->ps_ts == NULL) {
            printf("\n    query kit: ps_ts (the timestamp load) unavailable, query_timestamp does not judge the ratio");
         }
      }
   }
   FL_REL(bp);
   FL_REL(bv);
   if (k->ready < 0) {
      step_fail("kit creation failed (query items FAIL)");
   } else {
      if (k->ready > 0) {
         printf("\n");
      }
      step_ok();
   }
}

/* IMMUTABLE 顶点缓冲（每顶点 24 B，与 -gs 的顶点同形） */
static ID3D11Buffer *
q_vb(qkit_t *k, const float *v, UINT nverts)
{
   D3D11_BUFFER_DESC bd;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = nverts * 24u;
   bd.Usage = D3D11_USAGE_IMMUTABLE;
   bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
   D3D11_SUBRESOURCE_DATA init = { v, 0, 0 };
   ID3D11Buffer *vb = NULL;
   HRESULT hr = k->dev->lpVtbl->CreateBuffer(k->dev, &bd, &init, &vb);
   if (FAILED(hr) || vb == NULL) {
      FL_REL(vb);
   }
   return vb;
}

/* 只清屏（谓词只包住绘制：清屏要放在 SetPredication 之前，否则被跳过的清屏会留下上一笔的像素） */
static void
q_clear(qkit_t *k)
{
   const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
   k->ctx->lpVtbl->ClearRenderTargetView(k->ctx, k->rtv, black);
}

/* 设一次管线状态。时间戳项要连发多笔 Draw：状态只设一次，CPU 的提交时间才不会跟着绘制次数涨，
 * GPU 时间与墙钟的比例才有意义。 */
static void
q_set_state(qkit_t *k, ID3D11Buffer *vb, D3D11_PRIMITIVE_TOPOLOGY topo)
{
   D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)RT_SIZE, (float)RT_SIZE, 0.0f, 1.0f };
   UINT stride = 24, off = 0;
   ID3D11DeviceContext *ctx = k->ctx;
   ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &k->rtv, NULL);
   ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
   ctx->lpVtbl->RSSetState(ctx, k->rs);
   ctx->lpVtbl->IASetInputLayout(ctx, k->layout);
   ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 1, &vb, &stride, &off);
   ctx->lpVtbl->IASetPrimitiveTopology(ctx, topo);
   ctx->lpVtbl->VSSetShader(ctx, k->vs, NULL, 0);
   ctx->lpVtbl->GSSetShader(ctx, NULL, NULL, 0);
   ctx->lpVtbl->PSSetShader(ctx, k->ps, NULL, 0);
}

/* （可选）清屏 → 设状态 → 画 nverts 个顶点（不带 GS）。clear = 0 时不动渲染目标 */
static void
q_draw(qkit_t *k, ID3D11Buffer *vb, UINT nverts, D3D11_PRIMITIVE_TOPOLOGY topo, int clear)
{
   if (clear) {
      q_clear(k);
   }
   q_set_state(k, vb, topo);
   k->ctx->lpVtbl->Draw(k->ctx, nverts, 0);
}


/* 正中 32x32 像素的四边形（两个三角形、6 个顶点） */
static void
q_put_quad(float *v)
{
   float *p = v;
   p = gs_put(p, -0.5f, -0.5f, gs_red);
   p = gs_put(p, 0.5f, -0.5f, gs_red);
   p = gs_put(p, -0.5f, 0.5f, gs_red);
   p = gs_put(p, 0.5f, -0.5f, gs_red);
   p = gs_put(p, 0.5f, 0.5f, gs_red);
   gs_put(p, -0.5f, 0.5f, gs_red);
}

/* 盖满整张 64x64 的四边形（4096 个像素）：时间戳项用，同样的 CPU 提交次数下 GPU 的活多 4 倍 */
static void
q_put_full(float *v)
{
   float *p = v;
   p = gs_put(p, -1.0f, -1.0f, gs_red);
   p = gs_put(p, 1.0f, -1.0f, gs_red);
   p = gs_put(p, -1.0f, 1.0f, gs_red);
   p = gs_put(p, 1.0f, -1.0f, gs_red);
   p = gs_put(p, 1.0f, 1.0f, gs_red);
   gs_put(p, -1.0f, 1.0f, gs_red);
}

/* 读回核对：drawn = 1 时正中 16..47 必须是红、其余是清屏色；drawn = 0 时整张必须是清屏色（谓词为假的那一笔
 * 不能留下任何像素）。回 1 = 对，首个不符的像素打 got / want。 */
static int
q_check(qkit_t *k, const char *name, int drawn)
{
   unsigned w = 0, h = 0;
   unsigned char *img = snap_rgba(k->dev, k->ctx, k->rt, &w, &h);
   if (img == NULL) {
      printf("\n    %s: readback failed\n", name);
      return 0;
   }
   static const unsigned char red[4] = GS_R, black[4] = GS_K;
   int ok = 1;
   for (unsigned y = 0; y < h && ok; y++) {
      for (unsigned x = 0; x < w && ok; x++) {
         int inside = drawn && x >= 16 && x < 48 && y >= 16 && y < 48;
         const unsigned char *want = inside ? red : black;
         const unsigned char *g = img + ((size_t)y * w + x) * 4;
         for (int ch = 0; ch < 4 && ok; ch++) {
            int d = (int)g[ch] - (int)want[ch];
            if (d < -GS_TOL || d > GS_TOL) {
               printf("\n    %s: px(%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u\n", name, x, y, g[0], g[1], g[2], g[3],
                      want[0], want[1], want[2], want[3]);
               ok = 0;
            }
         }
      }
   }
   free(img);
   return ok;
}

/* 建查询；失败回 NULL 并把 CreateQuery 的 hr 写进 *hr_out */
static ID3D11Query *
q_new(qkit_t *k, D3D11_QUERY type, HRESULT *hr_out)
{
   D3D11_QUERY_DESC qd;
   qd.Query = type;
   qd.MiscFlags = 0;
   ID3D11Query *q = NULL;
   HRESULT hr = k->dev->lpVtbl->CreateQuery(k->dev, &qd, &q);
   if (hr_out != NULL) {
      *hr_out = hr;
   }
   return FAILED(hr) ? NULL : q;
}

/* Flush 一次再等查询回数据（最多 5 s，与 -gs / -so 同口径）；回最后一次 GetData 的 hr */
static HRESULT
q_wait(ID3D11DeviceContext *ctx, ID3D11Query *q, void *data, UINT size)
{
   HRESULT hr;
   double t0 = now_ms();
   ctx->lpVtbl->Flush(ctx);
   while ((hr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)q, data, size, 0)) == S_FALSE &&
          now_ms() - t0 < 5000.0) {
      Sleep(1);
   }
   return hr;
}

/* 时间戳项专用等待：与 q_wait 同语义，但不把等待本身算进墙钟。Sleep(1) 按系统节拍睡（没有
 * timeBeginPeriod(1) 时 12~16 ms），亚毫秒就完成的等待会被记成整整一个节拍——测时间戳时那段墙钟
 * 就是这么被撑到 12.953 ms 的。这里前 2 ms 用 SwitchToThread 自旋，之后才 Sleep(1) 让出 CPU；
 * 调用方在计时段内 timeBeginPeriod(1)，节拍不再决定精度。*ms_out 回本次等待的实际毫秒数。 */
static HRESULT
q_wait_spin(ID3D11DeviceContext *ctx, ID3D11Query *q, void *data, UINT size, double *ms_out)
{
   HRESULT hr;
   double t0 = now_ms();
   ctx->lpVtbl->Flush(ctx);
   for (;;) {
      hr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)q, data, size, 0);
      double ms = now_ms() - t0;
      if (hr != S_FALSE || ms >= 5000.0) {
         if (ms_out != NULL) {
            *ms_out = ms;
         }
         return hr;
      }
      if (ms < 2.0) {
         SwitchToThread();
      } else {
         Sleep(1);
      }
   }
}

/* query_occl：画 1024 个像素，计数必须精确相等。D3D 的遮挡计数是"通过深度测试的采样数"，不绑深度缓冲
 * （1x MSAA）时就是覆盖的像素数。顺带读回像素：计数 0 与"什么都没画上"要分得开。 */
static void
q_item_occlusion(qkit_t *k)
{
   const char *name = "query_occl";
   step_begin(name);
   if (!q_ready(k, name)) {
      return;
   }
   float v[6 * 6];
   q_put_quad(v);
   ID3D11Buffer *vb = q_vb(k, v, 6);
   HRESULT chr = E_FAIL, hr = E_FAIL;
   ID3D11Query *q = q_new(k, D3D11_QUERY_OCCLUSION, &chr);
   UINT64 n = 0;
   int pixels = 0;
   if (q != NULL && vb != NULL) {
      k->ctx->lpVtbl->Begin(k->ctx, (ID3D11Asynchronous *)q);
      q_draw(k, vb, 6, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, 1);
      k->ctx->lpVtbl->End(k->ctx, (ID3D11Asynchronous *)q);
      hr = q_wait(k->ctx, q, &n, sizeof(n));
      pixels = q_check(k, name, 1);
   }
   int ok = q != NULL && vb != NULL && hr == S_OK && n == QRY_PIXELS && pixels;
   qtest(ok, name, "count=%llu want %u, pixels %s, create=0x%08lx getdata=0x%08lx", (unsigned long long)n, QRY_PIXELS,
         pixels ? "match" : "mismatch", (unsigned long)chr, (unsigned long)hr);
   FL_REL(q);
   FL_REL(vb);
}

/* query_occl_pred：画了像素 → TRUE；Begin / End 之间不画 → FALSE。后者让"永远回 1"的实现过不了这一项。 */
static void
q_item_occl_pred(qkit_t *k)
{
   const char *name = "query_occl_pred";
   step_begin(name);
   if (!q_ready(k, name)) {
      return;
   }
   float v[6 * 6];
   q_put_quad(v);
   ID3D11Buffer *vb = q_vb(k, v, 6);
   HRESULT chr = E_FAIL, hr = E_FAIL, hr2 = E_FAIL;
   ID3D11Query *q = q_new(k, D3D11_QUERY_OCCLUSION_PREDICATE, &chr);
   ID3D11Query *q2 = q != NULL ? q_new(k, D3D11_QUERY_OCCLUSION_PREDICATE, NULL) : NULL;
   BOOL drawn = 0, blank = 1;
   if (q != NULL && q2 != NULL && vb != NULL) {
      k->ctx->lpVtbl->Begin(k->ctx, (ID3D11Asynchronous *)q);
      q_draw(k, vb, 6, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, 1);
      k->ctx->lpVtbl->End(k->ctx, (ID3D11Asynchronous *)q);
      k->ctx->lpVtbl->Begin(k->ctx, (ID3D11Asynchronous *)q2);
      k->ctx->lpVtbl->End(k->ctx, (ID3D11Asynchronous *)q2);
      hr = q_wait(k->ctx, q, &drawn, sizeof(drawn));
      hr2 = q_wait(k->ctx, q2, &blank, sizeof(blank));
   }
   int ok = q != NULL && q2 != NULL && vb != NULL && hr == S_OK && hr2 == S_OK && drawn == TRUE && blank == FALSE;
   qtest(ok, name, "after draw=%d (want 1), without draw=%d (want 0), create=0x%08lx getdata=0x%08lx/0x%08lx",
         (int)drawn, (int)blank, (unsigned long)chr, (unsigned long)hr, (unsigned long)hr2);
   FL_REL(q2);
   FL_REL(q);
   FL_REL(vb);
}

/* query_pred_true / query_pred_false：SetPredication 的两面。谓词由遮挡谓词查询给出——want_draw = 1 时先画一次
 * （结果 TRUE）、= 0 时 Begin / End 之间不画（结果 FALSE）。PredicateValue 传 FALSE（不取反：查询非 0 才画）。
 * 判据看渲染目标：谓词为假时那一笔一个像素都不许留下，为真时必须照画 1024 个。 */
static void
q_item_predication(qkit_t *k, int want_draw)
{
   const char *name = want_draw ? "query_pred_true" : "query_pred_false";
   step_begin(name);
   if (!q_ready(k, name)) {
      return;
   }
   float v[6 * 6];
   q_put_quad(v);
   ID3D11Buffer *vb = q_vb(k, v, 6);
   D3D11_QUERY_DESC qd;
   qd.Query = D3D11_QUERY_OCCLUSION_PREDICATE;
   qd.MiscFlags = 0;
   ID3D11Predicate *pred = NULL;
   HRESULT chr = k->dev->lpVtbl->CreatePredicate(k->dev, &qd, &pred);
   HRESULT hr = E_FAIL;
   BOOL val = 0;
   int pixels = 0;
   if (SUCCEEDED(chr) && pred != NULL && vb != NULL) {
      /* ID3D11Predicate 继承 ID3D11Query：Begin / End / GetData 直接用 */
      k->ctx->lpVtbl->Begin(k->ctx, (ID3D11Asynchronous *)pred);
      if (want_draw) {
         q_draw(k, vb, 6, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, 1);
      }
      k->ctx->lpVtbl->End(k->ctx, (ID3D11Asynchronous *)pred);
      hr = q_wait(k->ctx, (ID3D11Query *)pred, &val, sizeof(val));
      if (hr == S_OK && val == (want_draw ? TRUE : FALSE)) {
         q_clear(k); /* 谓词只包住这一笔绘制：清屏放在 SetPredication 之前 */
         k->ctx->lpVtbl->SetPredication(k->ctx, pred, FALSE);
         q_draw(k, vb, 6, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, 0);
         k->ctx->lpVtbl->SetPredication(k->ctx, NULL, FALSE);
         pixels = q_check(k, name, want_draw);
      }
   }
   int ok = SUCCEEDED(chr) && pred != NULL && vb != NULL && hr == S_OK && val == (want_draw ? TRUE : FALSE) && pixels;
   qtest(ok, name, "predicate=%d want %d, draw %s (%u px), create=0x%08lx getdata=0x%08lx", (int)val, want_draw,
         want_draw ? "must run" : "must be skipped", want_draw ? QRY_PIXELS : 0u, (unsigned long)chr,
         (unsigned long)hr);
   FL_REL(pred);
   FL_REL(vb);
}

/* query_timestamp：D3D 规定 TIMESTAMP 的单位就是 DISJOINT 报的 Frequency，两者必须一起用。判据：Frequency
 * 不为 0、Disjoint 为假、两个时间戳递增、两次之间的 GPU 时间与 QPC 量到的同一段墙钟时间在同一个数量级
 * （0.1x ~ 10x，那一段短于 QRY_TS_MIN_MS 时不判比值）；同样的量法做 QRY_TS_PASSES 轮，比值取最好的一轮。
 *
 * 比值要量的是驱动，不是探针自己，两处口径都得顾到：
 *  - 负载：两次时间戳之间必须是 GPU 真正耗时的活。轻活（1024 个像素的四边形）GPU 几十微秒就完了，
 *    墙钟全是 CPU 录制与提交的时间，比值小两三个数量级——那是负载不够，不是单位错。这里画全屏重片元
 *    （ps_ts，每像素 1024 次依赖 FMA），并按量到的每笔 GPU 时间把绘制次数放大到 QRY_TS_TARGET_MS
 *    上下，让 GPU 成为慢的一侧。
 *  - 墙钟：等完成用 q_wait_spin，且计时段内 timeBeginPeriod(1)。只按 q_wait 的 Sleep(1) 等，一次等待
 *    至少被记成一个系统节拍（板上 12~16 ms），0.1x 的下界永远过不去。 */

/* 一轮读数：两次时间戳（按各自报的 Frequency 折成毫秒）、同一段的墙钟与其中的 CPU 录制时间 */
typedef struct {
   double gpu_ms;
   double wall_ms;
   double submit_ms; /* 从 Begin 到 End(disjoint) 回来：CPU 录制这一轮命令的时间，不含等 GPU */
   UINT64 t0, t1;
   UINT64 freq;
   int disjoint;
   HRESULT hr;
} qts_run_t;

/* 一轮：两次时间戳之间画 draws 次全屏重负载，等这一段完成。墙钟含驱动提交与 GPU 执行 */
static void
q_ts_once(qkit_t *k, ID3D11Query *qdis, ID3D11Query *q0, ID3D11Query *q1, unsigned draws, qts_run_t *r)
{
   ID3D11DeviceContext *ctx = k->ctx;
   D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dis;
   memset(&dis, 0, sizeof(dis));
   memset(r, 0, sizeof(*r));
   r->hr = E_FAIL;
   double wall0 = now_ms();
   ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)qdis);
   ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)q0);
   ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)q0);
   for (unsigned i = 0; i < draws; i++) {
      ctx->lpVtbl->Draw(ctx, 6, 0);
   }
   ctx->lpVtbl->Begin(ctx, (ID3D11Asynchronous *)q1);
   ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)q1);
   ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)qdis);
   r->submit_ms = now_ms() - wall0; /* 这一段是纯 CPU 的：没有等待 */
   HRESULT hr = q_wait_spin(ctx, qdis, &dis, sizeof(dis), NULL); /* 等到完成：墙钟里含 GPU 执行 */
   r->wall_ms = now_ms() - wall0;
   r->freq = dis.Frequency;
   r->disjoint = dis.Disjoint ? 1 : 0;
   if (hr == S_OK && q_wait_spin(ctx, q0, &r->t0, sizeof(r->t0), NULL) != S_OK) {
      hr = E_FAIL;
   }
   if (hr == S_OK && q_wait_spin(ctx, q1, &r->t1, sizeof(r->t1), NULL) != S_OK) {
      hr = E_FAIL;
   }
   r->hr = hr;
   r->gpu_ms = (hr == S_OK && dis.Frequency != 0 && r->t1 > r->t0)
                  ? (double)(r->t1 - r->t0) * 1000.0 / (double)dis.Frequency
                  : -1.0;
}

static void
q_item_timestamp(qkit_t *k)
{
   const char *name = "query_timestamp";
   step_begin(name);
   if (!q_ready(k, name)) {
      return;
   }
   float v[6 * 6];
   q_put_full(v);
   ID3D11Buffer *vb = q_vb(k, v, 6);
   HRESULT chr = E_FAIL;
   ID3D11Query *qdis = q_new(k, D3D11_QUERY_TIMESTAMP_DISJOINT, &chr);
   ID3D11Query *q0 = qdis != NULL ? q_new(k, D3D11_QUERY_TIMESTAMP, NULL) : NULL;
   ID3D11Query *q1 = q0 != NULL ? q_new(k, D3D11_QUERY_TIMESTAMP, NULL) : NULL;
   qts_run_t runs[QRY_TS_PASSES];
   memset(runs, 0, sizeof(runs));
   unsigned npass = 0, draws = QRY_TS_DRAWS;
   int heavy = k->ps_ts != NULL; /* 重片元编不出来时不判比值（只判结构性判据），原因在 query kit 那行 */
   if (qdis != NULL && q0 != NULL && q1 != NULL && vb != NULL) {
      q_set_state(k, vb, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST); /* 状态在计时区间之外设好 */
      if (heavy) {
         k->ctx->lpVtbl->PSSetShader(k->ctx, k->ps_ts, NULL, 0);
      }
      q_clear(k);
      timeBeginPeriod(1); /* 等完成不按系统节拍睡：否则墙钟至少一个节拍 */
      for (; npass < QRY_TS_PASSES; npass++) {
         q_ts_once(k, qdis, q0, q1, draws, &runs[npass]);
         if (runs[npass].hr != S_OK) {
            /* 这一轮也要算进读数：下面的结构性判据据它判失败，不能静默跳过 */
            npass++;
            break;
         }
         /* 起量那轮的 GPU 时间太短：按每笔的量放大绘制次数再量，GPU 成为慢的一侧比值才有意义 */
         if (npass == 0 && heavy && runs[0].gpu_ms > 0.0 && runs[0].gpu_ms < QRY_TS_TARGET_MS) {
            double per = runs[0].gpu_ms / (double)draws;
            double need = per > 0.0 ? QRY_TS_TARGET_MS / per : (double)QRY_TS_MAX_DRAWS;
            unsigned want = need < (double)QRY_TS_MAX_DRAWS ? (unsigned)(need + 0.5) : QRY_TS_MAX_DRAWS;
            if (want > draws) {
               draws = want;
            }
         }
      }
      timeEndPeriod(1);
   }

   /* 结构性判据（hr、频率、不连续位、时间戳递增）每一轮都要过；比值取各轮里最好的一次——单轮会撞上
    * 别的作业或一次调度抖动，那一轮落在 0.1x～10x 之间才算对得上单位。没有一轮长过 QRY_TS_MIN_MS 时不判。 */
   int structural = qdis != NULL && q0 != NULL && q1 != NULL && vb != NULL && npass > 0;
   int judged = 0;
   unsigned besti = 0;
   double best_ratio = 0.0;
   for (unsigned i = 0; i < npass; i++) {
      if (runs[i].hr != S_OK || runs[i].freq == 0 || runs[i].disjoint != 0 || runs[i].gpu_ms < 0.0) {
         structural = 0;
         continue;
      }
      if (!heavy || runs[i].wall_ms <= 0.0 || runs[i].gpu_ms < QRY_TS_MIN_MS) {
         continue;
      }
      double ratio = runs[i].gpu_ms / runs[i].wall_ms;
      if (!judged || ratio > best_ratio) {
         best_ratio = ratio;
         besti = i;
      }
      judged = 1;
   }
   int ok = structural && (!judged || (best_ratio >= 0.1 && best_ratio <= 10.0));

   char ratios[64] = "n/a";
   size_t off = 0;
   for (unsigned i = 0; i < npass && off + 9u < sizeof(ratios); i++) {
      double rr = runs[i].wall_ms > 0.0 ? runs[i].gpu_ms / runs[i].wall_ms : 0.0;
      off += (size_t)snprintf(ratios + off, sizeof(ratios) - off, i == 0 ? "%.2f" : "/%.2f", rr);
   }
   qtest(ok, name, "freq=%llu disjoint=%d ts %llu -> %llu = %.3f ms vs wall %.3f ms (%.2fx%s), draws=%u, "
         "submit=%.3f ms, ratios %s, getdata=0x%08lx",
         (unsigned long long)runs[besti].freq, runs[besti].disjoint, (unsigned long long)runs[besti].t0,
         (unsigned long long)runs[besti].t1, runs[besti].gpu_ms, runs[besti].wall_ms, best_ratio,
         judged ? "" : ", ratio not judged < 0.05 ms", draws, runs[besti].submit_ms, ratios,
         (unsigned long)runs[besti].hr);
   FL_REL(q1);
   FL_REL(q0);
   FL_REL(qdis);
   FL_REL(vb);
}

/* query_pipeline：非索引直接绘制 6 个顶点 = 2 个三角形、覆盖 1024 个像素。IA 与 VS 的计数按绘制参数在 CPU 上
 * 能算准，要求精确相等；CInvocations 与 PSInvocations 各家的口径不同（tile 级裁剪、hidden surface removal），
 * 只要求下界：CInvocations >= 图元数、PSInvocations >= 覆盖的像素数。 */
static void
q_item_pipeline(qkit_t *k)
{
   const char *name = "query_pipeline";
   step_begin(name);
   if (!q_ready(k, name)) {
      return;
   }
   float v[6 * 6];
   q_put_quad(v);
   ID3D11Buffer *vb = q_vb(k, v, 6);
   D3D11_QUERY_DATA_PIPELINE_STATISTICS st;
   memset(&st, 0, sizeof(st));
   HRESULT chr = E_FAIL, hr = E_FAIL;
   ID3D11Query *q = q_new(k, D3D11_QUERY_PIPELINE_STATISTICS, &chr);
   if (q != NULL && vb != NULL) {
      k->ctx->lpVtbl->Begin(k->ctx, (ID3D11Asynchronous *)q);
      q_draw(k, vb, 6, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, 1);
      k->ctx->lpVtbl->End(k->ctx, (ID3D11Asynchronous *)q);
      hr = q_wait(k->ctx, q, &st, sizeof(st));
   }
   int ok = q != NULL && vb != NULL && hr == S_OK && st.IAVertices == 6 && st.IAPrimitives == 2 &&
            st.VSInvocations == 6 && st.PSInvocations >= QRY_PIXELS && st.CInvocations >= 2;
   qtest(ok, name,
         "IAVertices=%llu want 6, IAPrimitives=%llu want 2, VSInvocations=%llu want 6, PSInvocations=%llu want>=%u, "
         "CInvocations=%llu want>=2, create=0x%08lx getdata=0x%08lx",
         (unsigned long long)st.IAVertices, (unsigned long long)st.IAPrimitives, (unsigned long long)st.VSInvocations,
         (unsigned long long)st.PSInvocations, QRY_PIXELS, (unsigned long long)st.CInvocations, (unsigned long)chr,
         (unsigned long)hr);
   FL_REL(q);
   FL_REL(vb);
}

/* query_donotflush：带 D3D11_ASYNC_GETDATA_DONOTFLUSH 的 GetData 不能替调用者提交命令。三个测点：
 * 1. 建了查询、还没 Begin（查询不在飞行中）：运行时按无效调用回错（WARP = DXGI_ERROR_INVALID_CALL），只记不判；
 * 2. Begin + 一笔绘制 + End，但不 Flush（命令还在运行时的缓冲里）→ 必须 S_FALSE：这就是"提交前"；
 * 3. 不带 DONOTFLUSH 的 GetData（会 Flush 并等）→ 必须 S_OK：查询本身会完成。
 * 没有 d3dcompiler_47.dll 时第 2 步只发 Begin / End（也是一串命令），这一项照运行、不 SKIP。 */
static void
q_item_donotflush(qkit_t *k)
{
   const char *name = "query_donotflush";
   step_begin(name);
   float v[6 * 6];
   q_put_quad(v);
   ID3D11Buffer *vb = k->ready > 0 ? q_vb(k, v, 6) : NULL;
   HRESULT chr = E_FAIL;
   ID3D11Query *q = q_new(k, D3D11_QUERY_EVENT, &chr);
   HRESULT pre = E_FAIL, mid = E_FAIL, post = E_FAIL;
   if (q != NULL) {
      /* EVENT 查询不带数据：GetData 的缓冲必须是 NULL、长度 0（传别的长度运行时回 E_INVALIDARG） */
      pre = k->ctx->lpVtbl->GetData(k->ctx, (ID3D11Asynchronous *)q, NULL, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH);
      k->ctx->lpVtbl->Begin(k->ctx, (ID3D11Asynchronous *)q);
      if (vb != NULL) {
         q_draw(k, vb, 6, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, 1);
      }
      k->ctx->lpVtbl->End(k->ctx, (ID3D11Asynchronous *)q);
      mid = k->ctx->lpVtbl->GetData(k->ctx, (ID3D11Asynchronous *)q, NULL, 0, D3D11_ASYNC_GETDATA_DONOTFLUSH);
      post = q_wait(k->ctx, q, NULL, 0);
   }
   int ok = q != NULL && mid == S_FALSE && post == S_OK;
   qtest(ok, name, "not begun=0x%08lx (info), ended not flushed=0x%08lx (want S_FALSE), after flush=0x%08lx (want S_OK), "
         "create=0x%08lx", (unsigned long)pre, (unsigned long)mid, (unsigned long)post, (unsigned long)chr);
   FL_REL(q);
   FL_REL(vb);
}

/* query_occl_stats：遮挡查询与管线统计同时进行时按段计数。序列：开始遮挡 → 画一笔（遮挡计数）→
 * 开始统计 → 画一笔（统计的 PS 计数）→ 结束统计 → 再画一笔（通道还给遮挡）→ 结束遮挡。
 * 本驱动在 Mali 上两条查询共用一条"通过深度与模板测试的采样数"通道（pan_oq_owner.h）：
 * 遮挡只记第 1、3 笔（2 × 1024），统计的 PSInvocations 记第 2 笔（1024）。改前（后开始的接管、
 * 结束时谁也不还）遮挡只有第 1 笔（1024）。判据取下界：遮挡 ≥ 2 × 1024、PS ≥ 1024，
 * WARP 这类每条查询各自计数的参照（3 × 1024）同样通过。 */
static void
q_item_occl_stats(qkit_t *k)
{
   const char *name = "query_occl_stats";
   step_begin(name);
   if (!q_ready(k, name)) {
      return;
   }
   float v[6 * 6];
   q_put_quad(v);
   ID3D11Buffer *vb = q_vb(k, v, 6);
   D3D11_QUERY_DATA_PIPELINE_STATISTICS st;
   memset(&st, 0, sizeof(st));
   UINT64 occ = 0;
   HRESULT chr_o = E_FAIL, chr_s = E_FAIL, hr_o = E_FAIL, hr_s = E_FAIL;
   ID3D11Query *qo = q_new(k, D3D11_QUERY_OCCLUSION, &chr_o);
   ID3D11Query *qs = q_new(k, D3D11_QUERY_PIPELINE_STATISTICS, &chr_s);
   if (qo != NULL && qs != NULL && vb != NULL) {
      k->ctx->lpVtbl->Begin(k->ctx, (ID3D11Asynchronous *)qo);
      q_draw(k, vb, 6, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, 1);
      k->ctx->lpVtbl->Begin(k->ctx, (ID3D11Asynchronous *)qs);
      q_draw(k, vb, 6, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, 0);
      k->ctx->lpVtbl->End(k->ctx, (ID3D11Asynchronous *)qs);
      q_draw(k, vb, 6, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST, 0);
      k->ctx->lpVtbl->End(k->ctx, (ID3D11Asynchronous *)qo);
      hr_o = q_wait(k->ctx, qo, &occ, sizeof(occ));
      hr_s = q_wait(k->ctx, qs, &st, sizeof(st));
   }
   int ok = qo != NULL && qs != NULL && vb != NULL && hr_o == S_OK && hr_s == S_OK && occ >= 2u * QRY_PIXELS &&
            st.PSInvocations >= QRY_PIXELS;
   qtest(ok, name,
         "occlusion=%llu want>=%u (its own two segments), PSInvocations=%llu want>=%u (the statistics segment), "
         "create=0x%08lx/0x%08lx getdata=0x%08lx/0x%08lx",
         (unsigned long long)occ, 2u * QRY_PIXELS, (unsigned long long)st.PSInvocations, QRY_PIXELS, (unsigned long)chr_o,
         (unsigned long)chr_s, (unsigned long)hr_o, (unsigned long)hr_s);
   FL_REL(qs);
   FL_REL(qo);
   FL_REL(vb);
}

static void
run_query(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   qkit_t k;
   memset(&k, 0, sizeof(k));
   k.dev = dev;
   k.ctx = ctx;
   q_kit(&k);
   q_item_occlusion(&k);
   q_item_occl_pred(&k);
   q_item_predication(&k, 1); /* 谓词为真：照画 */
   q_item_predication(&k, 0); /* 谓词为假：跳过 */
   q_item_timestamp(&k);
   q_item_pipeline(&k);
   q_item_occl_stats(&k);
   q_item_donotflush(&k);
   ctx->lpVtbl->SetPredication(ctx, NULL, FALSE);
   ctx->lpVtbl->ClearState(ctx);
   FL_REL(k.layout);
   FL_REL(k.ps_ts);
   FL_REL(k.ps);
   FL_REL(k.vs);
   FL_REL(k.rs);
   FL_REL(k.rtv);
   FL_REL(k.rt);
}

/* ---- -appsel：真实应用选卡诊断 --------------------------------------------------------------------------------------
 * 开发板上的情况：放行档 2 下 Chrome 的 GPU 进程与 Honeyview 装的是 d3d11 + d3d10warp，没有
 * rk3588gpu_umd.dll、没有 UMD 日志（= 运行时没调我们的 OpenAdapter）；外壳宿主、dxgiadaptercache、dxdiag、
 * d3d11probe 都调到了。本模式把"运行时 / 应用在哪一步、按什么选了哪张卡、装了哪个 UMD"逐项摆出来。 */

#define APPSEL_MAX_AD 16
#define APPSEL_FIXED 17 /* n=0..14 空适配器 HARDWARE（5 组 FL × 3 组 flags）+ 15 WARP 对照 + 16 D3D12 */

typedef struct {
   const char *name;
   const D3D_FEATURE_LEVEL *fl;
   UINT nfl;
} appsel_flset_t;

static const D3D_FEATURE_LEVEL as_fl_111_100[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                                   D3D_FEATURE_LEVEL_10_0 };
static const D3D_FEATURE_LEVEL as_fl_110[] = { D3D_FEATURE_LEVEL_11_0 };
static const D3D_FEATURE_LEVEL as_fl_100[] = { D3D_FEATURE_LEVEL_10_0 };
static const D3D_FEATURE_LEVEL as_fl_111_91[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                                  D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3,  D3D_FEATURE_LEVEL_9_2,
                                                  D3D_FEATURE_LEVEL_9_1 };
/* def = pFeatureLevels 传 NULL（运行时缺省组 11_0..9_1）；111-91 = D2D / ANGLE 常见写法；110 = 只要 11_0 的应用 */
static const appsel_flset_t as_flsets[] = {
   { "def", NULL, 0 },
   { "111-100", as_fl_111_100, 4 },
   { "110", as_fl_110, 1 },
   { "100", as_fl_100, 1 },
   { "111-91", as_fl_111_91, 7 },
};
static const struct {
   const char *name;
   UINT flags;
} as_flags[] = {
   { "0", 0 },
   { "bgra", D3D11_CREATE_DEVICE_BGRA_SUPPORT },
   { "video", D3D11_CREATE_DEVICE_VIDEO_SUPPORT },
};

/* ID3D10Device 的 IID（d3d10.h 的 IID_ID3D10Device；不为一个 GUID 多拉一个头） */
static const GUID appsel_iid_d3d10device = { 0x9b7e4c0f, 0x342c, 0x4106, { 0xa1, 0x9f, 0x4f, 0x27, 0x04, 0xf6, 0x89, 0xf0 } };

enum { AS_D3D11_HW, AS_D3D11_WARP, AS_D3D12, AS_D3D11_ADAPTER };

typedef struct {
   int kind, flset, flags, adapter;
} appsel_item_t;

typedef HRESULT(WINAPI *PFN_APPSEL_D3D12CREATE)(IUnknown *, D3D_FEATURE_LEVEL, REFIID, void **);

/* 第 n 项是什么（n_ad = EnumAdapters1 的适配器数）；越界回 0 */
static int
appsel_item(int n, int n_ad, appsel_item_t *it)
{
   memset(it, 0, sizeof(*it));
   it->adapter = -1;
   if (n < 0) {
      return 0;
   }
   if (n < 15) {
      it->kind = AS_D3D11_HW;
      it->flset = n / 3;
      it->flags = n % 3;
      return 1;
   }
   if (n == 15 || n == 16) {
      it->kind = n == 15 ? AS_D3D11_WARP : AS_D3D12;
      return 1;
   }
   n -= APPSEL_FIXED;
   if (n >= 2 * n_ad) {
      return 0;
   }
   it->kind = AS_D3D11_ADAPTER;
   it->adapter = n / 2;
   it->flset = (n % 2) == 0 ? 4 : 2; /* 111-91 + bgra（D2D / ANGLE）；110 + 0（只要 11_0） */
   it->flags = (n % 2) == 0 ? 1 : 0;
   return 1;
}

/* 项的描述字段（子进程关键行与父进程补行共用） */
static void
appsel_desc(const appsel_item_t *it, const LUID *ad_luid, char *out, size_t outsz)
{
   char ad[48] = "null";
   if (it->kind == AS_D3D11_ADAPTER) {
      if (ad_luid != NULL) {
         snprintf(ad, sizeof(ad), "a%d:%08x:%08x", it->adapter, (unsigned)ad_luid->HighPart, (unsigned)ad_luid->LowPart);
      } else {
         snprintf(ad, sizeof(ad), "a%d", it->adapter);
      }
   }
   if (it->kind == AS_D3D11_WARP) {
      snprintf(out, outsz, "api=d3d11 adapter=null drv=warp fl_req=def flags=0");
   } else if (it->kind == AS_D3D12) {
      snprintf(out, outsz, "api=d3d12 adapter=null drv=hw fl_req=110 flags=-");
   } else {
      snprintf(out, outsz, "api=d3d11 adapter=%s drv=%s fl_req=%s flags=%s", ad, it->kind == AS_D3D11_HW ? "hw" : "unknown",
               as_flsets[it->flset].name, as_flags[it->flags].name);
   }
}

typedef struct {
   HMODULE m[1024];
   DWORD n;
} appsel_mods_t;

static void
appsel_modsnap(appsel_mods_t *s)
{
   DWORD need = 0;
   s->n = 0;
   if (K32EnumProcessModules(GetCurrentProcess(), s->m, (DWORD)sizeof(s->m), &need)) {
      s->n = need / (DWORD)sizeof(HMODULE);
      if (s->n > 1024) {
         s->n = 1024;
      }
   }
}

/* 宽路径的 basename 转 UTF-8 */
static void
wbase_utf8(const WCHAR *path, char *out, size_t outsz)
{
   const WCHAR *b = path;
   for (const WCHAR *p = path; *p; ++p) {
      if (*p == L'\\' || *p == L'/') {
         b = p + 1;
      }
   }
   wdesc_to_utf8(b, out, outsz);
}

/* b 里有、a 里没有的模块（名字取 GetModuleFileNameW：装载时用的大小写原样，D3D10Warp.dll 与 d3d10warp.dll
 * 分得开），逗号分隔；装不下的记 +N */
static void
appsel_modsnew(const appsel_mods_t *a, const appsel_mods_t *b, char *out, size_t outsz)
{
   size_t len = 0;
   int extra = 0;
   out[0] = 0;
   for (DWORD i = 0; i < b->n; i++) {
      int seen = 0;
      for (DWORD j = 0; j < a->n && !seen; j++) {
         seen = a->m[j] == b->m[i];
      }
      if (seen) {
         continue;
      }
      WCHAR wp[MAX_PATH];
      char nm[MAX_PATH];
      if (GetModuleFileNameW(b->m[i], wp, MAX_PATH) == 0) {
         wcscpy(wp, L"?");
      }
      wbase_utf8(wp, nm, sizeof(nm));
      const size_t nl = strlen(nm);
      if (len + nl + 2 + 8 > outsz) {
         extra++;
         continue;
      }
      if (len) {
         out[len++] = ',';
      }
      memcpy(out + len, nm, nl);
      len += nl;
      out[len] = 0;
   }
   if (len == 0 && extra == 0) {
      snprintf(out, outsz, "-");
   } else if (extra) {
      snprintf(out + len, outsz - len, "%s+%d", len ? "," : "", extra);
   }
}

/* CreateDXGIFactory1 + EnumAdapters1 全列；回适配器数（*pf 为 NULL = 工厂建不成） */
static int
appsel_enum(IDXGIFactory1 **pf, IDXGIAdapter1 **ads, DXGI_ADAPTER_DESC1 *descs)
{
   int n = 0;
   *pf = NULL;
   if (FAILED(CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)pf)) || *pf == NULL) {
      *pf = NULL;
      return 0;
   }
   for (int i = 0; i < APPSEL_MAX_AD; i++) {
      IDXGIAdapter1 *a = NULL;
      if ((*pf)->lpVtbl->EnumAdapters1(*pf, (UINT)i, &a) != S_OK || a == NULL) {
         break;
      }
      memset(&descs[n], 0, sizeof(descs[n]));
      a->lpVtbl->GetDesc1(a, &descs[n]);
      ads[n++] = a;
   }
   return n;
}

static void
appsel_unenum(IDXGIFactory1 *f, IDXGIAdapter1 **ads, int n)
{
   for (int i = 0; i < n; i++) {
      ads[i]->lpVtbl->Release(ads[i]);
   }
   if (f) {
      f->lpVtbl->Release(f);
   }
}

static int
appsel_luid_idx(const DXGI_ADAPTER_DESC1 *descs, int n, LUID l)
{
   for (int i = 0; i < n; i++) {
      if (descs[i].AdapterLuid.LowPart == l.LowPart && descs[i].AdapterLuid.HighPart == l.HighPart) {
         return i;
      }
   }
   return -1;
}

/* 三件式部署下本项目的驱动是转发 DLL + 两份真驱动。umd= / pre= / APPSEL-LISTING /
 * APPSEL-UMDLOAD 三个名字都认：本进程装了任一份就算 umd=1（失败项可能仅装了真驱动）。 */
/* 另认 32 位 x86 版 rk3588gpu_umd_x86.dll（UserModeDriverNameWow 直接指向它，不经转发 DLL）。 */
static const char *const g_umd_names[] = { "rk3588gpu_umd.dll", "rk3588gpu_umd_arm64.dll", "rk3588gpu_umd_x64.dll",
                                           "rk3588gpu_umd_x86.dll" };

static int
umd_loaded_any(void)
{
   for (unsigned i = 0; i < sizeof(g_umd_names) / sizeof(g_umd_names[0]); i++) {
      if (GetModuleHandleA(g_umd_names[i]) != NULL) {
         return 1;
      }
   }
   return 0;
}

static int
is_umd_basename(const char *b)
{
   for (unsigned i = 0; i < sizeof(g_umd_names) / sizeof(g_umd_names[0]); i++) {
      if (ci_contains(b, g_umd_names[i])) {
         return 1;
      }
   }
   return 0;
}

/* -appsel-one <n>（子进程）：建一项设备，打一行 APPSEL。无看门狗 / 无横幅（父进程限时收割，同 -sharechild） */
static int
run_appsel_one(int n)
{
   static appsel_mods_t s0, s1;
   IDXGIFactory1 *f = NULL;
   IDXGIAdapter1 *ads[APPSEL_MAX_AD];
   DXGI_ADAPTER_DESC1 descs[APPSEL_MAX_AD];
   int n_ad = 0;
   appsel_item_t it;
   char desc[160], mods[480], fl_s[16] = "-", luid_s[32] = "-", dev_s[16] = "-", pre[24];
   HRESULT hr = E_FAIL;
   ID3D11Device *d11 = NULL;
   ID3D11DeviceContext *c11 = NULL;
   ID3D12Device *d12 = NULL;
   D3D_FEATURE_LEVEL got = (D3D_FEATURE_LEVEL)0;
   LUID dl;
   int have_dl = 0;
   PFN_APPSEL_D3D12CREATE pfn12 = NULL;

   g_step = "appsel_one";
   memset(&dl, 0, sizeof(dl));
   if (n >= APPSEL_FIXED) {
      n_ad = appsel_enum(&f, ads, descs); /* 指定适配器的项先枚举（应用也得先枚举才拿得到适配器） */
   }
   if (!appsel_item(n, n_ad, &it)) {
      printf("APPSEL n=%d hr=bad_item adapters=%d\n", n, n_ad);
      appsel_unenum(f, ads, n_ad);
      return EXIT_USAGE;
   }
   appsel_desc(&it, it.kind == AS_D3D11_ADAPTER ? &descs[it.adapter].AdapterLuid : NULL, desc, sizeof(desc));
   if (it.kind == AS_D3D12) {
      HMODULE m12 = LoadLibraryA("d3d12.dll"); /* 先装 d3d12.dll：mods 只记建设备本身新装的模块 */
      pfn12 = m12 ? (PFN_APPSEL_D3D12CREATE)(void *)(uintptr_t)GetProcAddress(m12, "D3D12CreateDevice") : NULL;
   }
   {
      const int pu = umd_loaded_any(); /* 三个名字都认 */
      const int pw = GetModuleHandleA("d3d10warp.dll") != NULL;
      snprintf(pre, sizeof(pre), "%s", pu && pw ? "umd+warp" : pu ? "umd" : pw ? "warp" : "-");
   }
   appsel_modsnap(&s0);
   const double t0 = now_ms();
   if (it.kind == AS_D3D11_HW || it.kind == AS_D3D11_ADAPTER) {
      const int byad = it.kind == AS_D3D11_ADAPTER;
      hr = D3D11CreateDevice(byad ? (IDXGIAdapter *)ads[it.adapter] : NULL,
                             byad ? D3D_DRIVER_TYPE_UNKNOWN : D3D_DRIVER_TYPE_HARDWARE, NULL, as_flags[it.flags].flags,
                             as_flsets[it.flset].fl, as_flsets[it.flset].nfl, D3D11_SDK_VERSION, &d11, &got, &c11);
   } else if (it.kind == AS_D3D11_WARP) {
      hr = D3D11CreateDevice(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, NULL, 0, D3D11_SDK_VERSION, &d11, &got, &c11);
   } else {
      hr = pfn12 ? pfn12(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&d12)
                 : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
   }
   const double ms = now_ms() - t0;
   appsel_modsnap(&s1);
   const int umd = umd_loaded_any(); /* 三个名字都认 */
   const int warp = GetModuleHandleA("d3d10warp.dll") != NULL;
   appsel_modsnew(&s0, &s1, mods, sizeof(mods));
   if (d11 != NULL) {
      IDXGIDevice *dx = NULL;
      snprintf(fl_s, sizeof(fl_s), "%s", fl_name(got));
      if (SUCCEEDED(d11->lpVtbl->QueryInterface(d11, &IID_IDXGIDevice, (void **)&dx)) && dx != NULL) {
         IDXGIAdapter *da = NULL;
         if (SUCCEEDED(dx->lpVtbl->GetAdapter(dx, &da)) && da != NULL) {
            DXGI_ADAPTER_DESC dd;
            memset(&dd, 0, sizeof(dd));
            if (SUCCEEDED(da->lpVtbl->GetDesc(da, &dd))) {
               dl = dd.AdapterLuid;
               have_dl = 1;
            }
            da->lpVtbl->Release(da);
         }
         dx->lpVtbl->Release(dx);
      }
   } else if (d12 != NULL) {
      snprintf(fl_s, sizeof(fl_s), "11_0+");
      d12->lpVtbl->GetAdapterLuid(d12, &dl);
      have_dl = 1;
   }
   if (have_dl) {
      if (f == NULL) {
         n_ad = appsel_enum(&f, ads, descs); /* 空适配器项：建完再枚举，只为把设备的 LUID 对回 aN */
      }
      const int di = appsel_luid_idx(descs, n_ad, dl);
      snprintf(luid_s, sizeof(luid_s), "%08x:%08x", (unsigned)dl.HighPart, (unsigned)dl.LowPart);
      if (di >= 0) {
         snprintf(dev_s, sizeof(dev_s), "a%d", di);
      } else {
         snprintf(dev_s, sizeof(dev_s), "?");
      }
   }
   printf("APPSEL n=%d %s hr=0x%08lx fl=%s luid=%s dev=%s umd=%d warp=%d pre=%s ms=%.1f pid=%lu mods=%s\n", n, desc,
          (unsigned long)hr, fl_s, luid_s, dev_s, umd, warp, pre, ms, (unsigned long)GetCurrentProcessId(), mods);
   fflush(stdout);
   if (c11) {
      c11->lpVtbl->Release(c11);
   }
   if (d11) {
      d11->lpVtbl->Release(d11);
   }
   if (d12) {
      d12->lpVtbl->Release(d12);
   }
   appsel_unenum(f, ads, n_ad);
   return 0;
}

static const char *
appsel_machine(unsigned m)
{
   switch (m) {
   case 0: return "none";
   case IMAGE_FILE_MACHINE_I386: return "x86";
   case IMAGE_FILE_MACHINE_AMD64: return "x64";
   case IMAGE_FILE_MACHINE_ARM64: return "arm64";
   case IMAGE_FILE_MACHINE_ARMNT: return "arm";
   default: return "?";
   }
}

/* 位名串：v 的每个置位取 nm[i]（没有名字的打 bitN）；全 0 打 none */
static void
appsel_bits(unsigned v, const char *const *nm, unsigned nn, char *out, size_t outsz)
{
   size_t len = 0;
   out[0] = 0;
   for (unsigned i = 0; i < 32 && len + 24 < outsz; i++) {
      if (v & (1u << i)) {
         int w = i < nn ? snprintf(out + len, outsz - len, "%s%s", len ? "|" : "", nm[i])
                        : snprintf(out + len, outsz - len, "%sbit%u", len ? "|" : "", i);
         if (w > 0) {
            len += (size_t)w;
         }
      }
   }
   if (len == 0) {
      snprintf(out, outsz, "none");
   }
}

/* D3DKMT_ADAPTERTYPE 的位（d3dkmthk.h 的位域次序） */
static void
appsel_typebits(unsigned v, char *out, size_t outsz)
{
   static const char *const nm[] = { "render",      "display",   "software",       "post",         "hybrid_discrete",
                                     "hybrid_integrated", "indirect_display", "paravirtualized", "acg",
                                     "set_timings_from_vidpn", "detachable", "compute_only", "prototype", "runtime_pm" };
   appsel_bits(v, nm, (unsigned)(sizeof(nm) / sizeof(nm[0])), out, outsz);
}

/* 文件的 PE 架构（装载配置里有 CHPE 元数据：arm64 → arm64x、x64 → arm64ec）、有无资源节、文件版本 */
static void
appsel_pe(const WCHAR *path, char *out, size_t outsz)
{
   const char *kind = "bad_pe";
   int rsrc = -1;
   char ver[48] = "none";
   HANDLE fh = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
   if (fh == INVALID_HANDLE_VALUE) {
      snprintf(out, outsz, "machine=open_err_%lu", (unsigned long)GetLastError());
      return;
   }
   LARGE_INTEGER sz;
   sz.QuadPart = 0;
   GetFileSizeEx(fh, &sz);
   HANDLE mh = CreateFileMappingW(fh, NULL, PAGE_READONLY, 0, 0, NULL);
   const unsigned char *b = mh ? (const unsigned char *)MapViewOfFile(mh, FILE_MAP_READ, 0, 0, 0) : NULL;
   const unsigned long long n = (unsigned long long)sz.QuadPart;
   if (b != NULL && n >= sizeof(IMAGE_DOS_HEADER)) {
      const IMAGE_DOS_HEADER *dos = (const IMAGE_DOS_HEADER *)b;
      const unsigned long long pe = (unsigned long long)(DWORD)dos->e_lfanew;
      if (dos->e_magic == IMAGE_DOS_SIGNATURE && pe + sizeof(IMAGE_NT_HEADERS32) <= n) {
         const IMAGE_NT_HEADERS32 *nt32 = (const IMAGE_NT_HEADERS32 *)(b + pe);
         const unsigned mach = nt32->FileHeader.Machine;
         kind = appsel_machine(mach);
         if (nt32->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC && pe + sizeof(IMAGE_NT_HEADERS64) <= n) {
            const IMAGE_NT_HEADERS64 *nt = (const IMAGE_NT_HEADERS64 *)(b + pe);
            const IMAGE_DATA_DIRECTORY *dd = nt->OptionalHeader.DataDirectory;
            const DWORD ndd = nt->OptionalHeader.NumberOfRvaAndSizes;
            rsrc = ndd > IMAGE_DIRECTORY_ENTRY_RESOURCE && dd[IMAGE_DIRECTORY_ENTRY_RESOURCE].VirtualAddress != 0;
            const unsigned long long sec0 =
               pe + offsetof(IMAGE_NT_HEADERS64, OptionalHeader) + nt->FileHeader.SizeOfOptionalHeader;
            const unsigned nsec = nt->FileHeader.NumberOfSections;
            if (ndd > IMAGE_DIRECTORY_ENTRY_LOAD_CONFIG && dd[IMAGE_DIRECTORY_ENTRY_LOAD_CONFIG].VirtualAddress != 0 &&
                sec0 + (unsigned long long)nsec * sizeof(IMAGE_SECTION_HEADER) <= n) {
               const DWORD rva = dd[IMAGE_DIRECTORY_ENTRY_LOAD_CONFIG].VirtualAddress;
               const IMAGE_SECTION_HEADER *sh = (const IMAGE_SECTION_HEADER *)(b + sec0);
               for (unsigned i = 0; i < nsec; i++) {
                  const DWORD va = sh[i].VirtualAddress;
                  const DWORD span = sh[i].Misc.VirtualSize > sh[i].SizeOfRawData ? sh[i].Misc.VirtualSize : sh[i].SizeOfRawData;
                  if (rva >= va && rva - va < span) {
                     const unsigned long long off = (unsigned long long)(rva - va) + sh[i].PointerToRawData;
                     if (off + sizeof(IMAGE_LOAD_CONFIG_DIRECTORY64) <= n) {
                        const IMAGE_LOAD_CONFIG_DIRECTORY64 *lc = (const IMAGE_LOAD_CONFIG_DIRECTORY64 *)(b + off);
                        if (lc->Size >= offsetof(IMAGE_LOAD_CONFIG_DIRECTORY64, CHPEMetadataPointer) + 8 &&
                            lc->CHPEMetadataPointer != 0) {
                           kind = mach == IMAGE_FILE_MACHINE_ARM64 ? "arm64x" : mach == IMAGE_FILE_MACHINE_AMD64 ? "arm64ec" : kind;
                        }
                     }
                     break;
                  }
               }
            }
         }
      }
   }
   if (b) {
      UnmapViewOfFile(b);
   }
   if (mh) {
      CloseHandle(mh);
   }
   CloseHandle(fh);
   /* 文件版本：直接读 RT_VERSION 资源里的 VS_FIXEDFILEINFO（按映像资源装，不查架构，x64 进程也读得了 ARM64 文件）。
    * 不用 GetFileVersionInfo：它对没清单的程序给系统 DLL 报兼容版本号（PC 实测 d3d10warp.dll 报 6.2.26100.9278） */
   HMODULE rm = LoadLibraryExW(path, NULL, LOAD_LIBRARY_AS_IMAGE_RESOURCE | LOAD_LIBRARY_AS_DATAFILE);
   if (rm != NULL) {
      HRSRC rs = FindResourceW(rm, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16) /* RT_VERSION */);
      HGLOBAL rg = rs ? LoadResource(rm, rs) : NULL;
      const unsigned char *rp = rg ? (const unsigned char *)LockResource(rg) : NULL;
      const DWORD rsz = rs ? SizeofResource(rm, rs) : 0;
      for (DWORD o = 0; rp != NULL && o + sizeof(VS_FIXEDFILEINFO) <= rsz && o < 256; o += 4) {
         const VS_FIXEDFILEINFO *ffi = (const VS_FIXEDFILEINFO *)(rp + o);
         if (ffi->dwSignature == 0xFEEF04BDu) {
            snprintf(ver, sizeof(ver), "%u.%u.%u.%u", HIWORD(ffi->dwFileVersionMS), LOWORD(ffi->dwFileVersionMS),
                     HIWORD(ffi->dwFileVersionLS), LOWORD(ffi->dwFileVersionLS));
            break;
         }
      }
      FreeLibrary(rm);
   }
   snprintf(out, outsz, "machine=%s rsrc=%d filever=%s", kind, rsrc, ver);
}

static NTSTATUS
appsel_qai(D3DKMT_HANDLE h, KMTQUERYADAPTERINFOTYPE t, void *p, UINT sz)
{
   D3DKMT_QUERYADAPTERINFO q;
   memset(&q, 0, sizeof(q));
   q.hAdapter = h;
   q.Type = t;
   q.pPrivateDriverData = p;
   q.PrivateDriverDataSize = sz;
   return D3DKMTQueryAdapterInfo(&q);
}

/* 缺省选适配器用的适配器信息（DXGI 枚举出来的）。 */
typedef struct {
   char desc[160];
   UINT vendor;
   UINT luid_high;
   UINT luid_low;
   UINT type_bits;    /* D3DKMT_ADAPTERTYPE 的位 */
   int type_ok;       /* 类型查询是否成功 */
   ULONG type_status; /* 失败时的状态码 */
} pick_adapter;

/* 查适配器类型（D3DKMT_ADAPTERTYPE）；成功返回 0 并给出类型位，失败返回状态码。
 * 查不到不排除该适配器，只把状态码带出去打一行原因。 */
static ULONG
pick_adapter_type(LUID luid, UINT *bits)
{
   D3DKMT_OPENADAPTERFROMLUID oa;
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = luid;
   const NTSTATUS st = D3DKMTOpenAdapterFromLuid(&oa);
   if (st != 0) {
      return (ULONG)st;
   }
   D3DKMT_ADAPTERTYPE at;
   memset(&at, 0, sizeof(at));
   const NTSTATUS st_at = appsel_qai(oa.hAdapter, KMTQAITYPE_ADAPTERTYPE, &at, (UINT)sizeof(at));
   D3DKMT_CLOSEADAPTER ca;
   memset(&ca, 0, sizeof(ca));
   ca.hAdapter = oa.hAdapter;
   D3DKMTCloseAdapter(&ca);
   if (st_at != 0) {
      return (ULONG)st_at;
   }
   *bits = at.Value;
   return 0;
}

/* 按公共规则选适配器并打原因行；返回选中的序号（没有候选是 -1）。
 * 公共规则在 tests\common\adapterpick.h：间接显示设备与不支持渲染的排除；名字含
 * RK3588 且 VendorId=0x50434b52 的候选，多个时取序号最小的。
 * 同一理由只写一遍，后面的只写计数（写明跟哪个适配器同理由）。 */
static int
pick_select_adapter(const pick_adapter *list, int n)
{
   adpick_adapter in[ADPICK_MAX_ADAPTERS];
   adpick_result res;
   int i;
   for (i = 0; i < n && i < ADPICK_MAX_ADAPTERS; ++i) {
      in[i].desc = list[i].desc;
      in[i].vendor_id = list[i].vendor;
      in[i].luid_high = list[i].luid_high;
      in[i].luid_low = list[i].luid_low;
      in[i].type_bits = list[i].type_bits;
      in[i].type_query_ok = list[i].type_ok;
      in[i].type_query_status = list[i].type_status;
   }
   adpick_select(in, n, &res);
   for (i = 0; i < n && i < ADPICK_MAX_ADAPTERS; ++i) {
      const char *kind = (i == res.chosen) ? "SELECT"
                         : (res.reason[i] == ADPICK_R_CANDIDATE) ? "NOTE" : "EXCLUDE";
      char tbuf[16];
      if (list[i].type_ok) {
         snprintf(tbuf, sizeof(tbuf), "0x%04x", list[i].type_bits);
      } else {
         snprintf(tbuf, sizeof(tbuf), "?");
      }
      if (res.repeat[i] == 1) {
         printf("    %s adapter[%d]: \"%s\" luid=0x%08x:0x%08x type=%s reason=%s\n", kind, i, list[i].desc,
                list[i].luid_high, list[i].luid_low, tbuf, adpick_reason_text(res.reason[i], list[i].type_ok));
      } else {
         printf("    %s adapter[%d]: \"%s\" luid=0x%08x:0x%08x type=%s reason=same as adapter[%d] (%d)\n", kind, i,
                list[i].desc, list[i].luid_high, list[i].luid_low, tbuf, res.first_of_reason[i], res.repeat[i]);
      }
      if (!list[i].type_ok) {
         printf("    NOTE adapter[%d]: \"%s\" luid=0x%08x:0x%08x adapter type query failed 0x%08lx\n", i,
                list[i].desc, list[i].luid_high, list[i].luid_low, (unsigned long)list[i].type_status);
      }
   }
   return res.chosen;
}

/* APPSEL-KMT 行；DX11 档 UMD 路径回填 umd11（取不到为空串） */
static void
appsel_kmt(int idx, LUID luid, WCHAR *umd11, size_t umd11_n)
{
   static const struct {
      KMTUMDVERSION v;
      const char *n;
   } vs[] = { { KMTUMDVERSION_DX10, "umd10" }, { KMTUMDVERSION_DX11, "umd11" }, { KMTUMDVERSION_DX12, "umd12" } };
   D3DKMT_OPENADAPTERFROMLUID oa;
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = luid;
   umd11[0] = 0;
   NTSTATUS st = D3DKMTOpenAdapterFromLuid(&oa);
   if (st != 0) {
      printf("APPSEL-KMT a%d open status=0x%08lx\n", idx, (unsigned long)st);
      return;
   }
   D3DKMT_ADAPTERTYPE at;
   memset(&at, 0, sizeof(at));
   const NTSTATUS st_at = appsel_qai(oa.hAdapter, KMTQAITYPE_ADAPTERTYPE, &at, (UINT)sizeof(at));
   D3DKMT_DRIVERVERSION wddm = (D3DKMT_DRIVERVERSION)0;
   const NTSTATUS st_dv = appsel_qai(oa.hAdapter, KMTQAITYPE_DRIVERVERSION, &wddm, (UINT)sizeof(wddm));
   char bits[256];
   appsel_typebits(at.Value, bits, sizeof(bits));
   printf("APPSEL-KMT a%d type=", idx);
   if (st_at == 0) {
      printf("0x%x(%s)", at.Value, bits);
   } else {
      printf("status_0x%08lx", (unsigned long)st_at);
   }
   if (st_dv == 0) {
      printf(" wddm=%u", (unsigned)wddm);
   } else {
      printf(" wddm=status_0x%08lx", (unsigned long)st_dv);
   }
   for (unsigned i = 0; i < sizeof(vs) / sizeof(vs[0]); i++) {
      D3DKMT_UMDFILENAMEINFO u;
      memset(&u, 0, sizeof(u));
      u.Version = vs[i].v;
      st = appsel_qai(oa.hAdapter, KMTQAITYPE_UMDRIVERNAME, &u, (UINT)sizeof(u));
      if (st == 0) {
         char p8[MAX_PATH * 3];
         u.UmdFileName[MAX_PATH - 1] = 0;
         wdesc_to_utf8(u.UmdFileName, p8, sizeof(p8));
         printf(" %s=\"%s\"", vs[i].n, p8);
         if (vs[i].v == KMTUMDVERSION_DX11) {
            wcsncpy(umd11, u.UmdFileName, umd11_n - 1);
            umd11[umd11_n - 1] = 0;
         }
      } else {
         printf(" %s=status_0x%08lx", vs[i].n, (unsigned long)st);
      }
   }
   printf("\n");
   D3DKMT_CLOSEADAPTER ca;
   ca.hAdapter = oa.hAdapter;
   D3DKMTCloseAdapter(&ca);
}

static void
appsel_ver(LARGE_INTEGER v, char *out, size_t outsz)
{
   snprintf(out, outsz, "%u.%u.%u.%u", HIWORD((DWORD)v.HighPart), LOWORD((DWORD)v.HighPart), HIWORD(v.LowPart),
            LOWORD(v.LowPart));
}

/* 一个适配器的 APPSEL-ADAPTER / -KMT / -UMDFILE / -OUTPUT 行 */
static void
appsel_list_adapter(int i, IDXGIAdapter1 *ad, const DXGI_ADAPTER_DESC1 *d1, WCHAR *umd11, size_t umd11_n)
{
   static const char *const f3[] = { "remote", "software", "acg_compatible", "monitored_fences", "non_monitored_fences",
                                     "keyed_mutex_conformance" };
   char name[160], bits[200], v1s[32], v2s[32], pe[160];
   IDXGIAdapter4 *a4 = NULL;
   wdesc_to_utf8(d1->Description, name, sizeof(name));
   if (SUCCEEDED(ad->lpVtbl->QueryInterface(ad, &IID_IDXGIAdapter4, (void **)&a4)) && a4 != NULL) {
      DXGI_ADAPTER_DESC3 d3;
      memset(&d3, 0, sizeof(d3));
      const HRESULT hd = a4->lpVtbl->GetDesc3(a4, &d3);
      appsel_bits((unsigned)d3.Flags, f3, (unsigned)(sizeof(f3) / sizeof(f3[0])), bits, sizeof(bits));
      wdesc_to_utf8(d3.Description, name, sizeof(name));
      printf("APPSEL-ADAPTER a%d luid=%08x:%08x desc=\"%s\" ven=0x%04x dev=0x%04x subsys=0x%08x rev=%u vmem=%llu "
             "sysmem=%llu shared=%llu flags3=0x%x(%s) gfx_preempt=%d compute_preempt=%d desc3_hr=0x%08lx\n",
             i, (unsigned)d3.AdapterLuid.HighPart, (unsigned)d3.AdapterLuid.LowPart, name, d3.VendorId, d3.DeviceId,
             d3.SubSysId, d3.Revision, (unsigned long long)d3.DedicatedVideoMemory,
             (unsigned long long)d3.DedicatedSystemMemory, (unsigned long long)d3.SharedSystemMemory, (unsigned)d3.Flags,
             bits, (int)d3.GraphicsPreemptionGranularity, (int)d3.ComputePreemptionGranularity, (unsigned long)hd);
      a4->lpVtbl->Release(a4);
   } else {
      printf("APPSEL-ADAPTER a%d luid=%08x:%08x desc=\"%s\" ven=0x%04x dev=0x%04x subsys=0x%08x rev=%u vmem=%llu "
             "sysmem=%llu shared=%llu flags1=0x%x (no IDXGIAdapter4)\n",
             i, (unsigned)d1->AdapterLuid.HighPart, (unsigned)d1->AdapterLuid.LowPart, name, d1->VendorId, d1->DeviceId,
             d1->SubSysId, d1->Revision, (unsigned long long)d1->DedicatedVideoMemory,
             (unsigned long long)d1->DedicatedSystemMemory, (unsigned long long)d1->SharedSystemMemory,
             (unsigned)d1->Flags);
   }
   LARGE_INTEGER v1, v2;
   v1.QuadPart = 0;
   v2.QuadPart = 0;
   const HRESULT h1 = ad->lpVtbl->CheckInterfaceSupport(ad, &IID_IDXGIDevice, &v1);
   const HRESULT h2 = ad->lpVtbl->CheckInterfaceSupport(ad, &appsel_iid_d3d10device, &v2);
   appsel_ver(v1, v1s, sizeof(v1s));
   appsel_ver(v2, v2s, sizeof(v2s));
   printf("APPSEL-UMDVER a%d IDXGIDevice hr=0x%08lx ver=%s; ID3D10Device hr=0x%08lx ver=%s\n", i, (unsigned long)h1,
          SUCCEEDED(h1) ? v1s : "-", (unsigned long)h2, SUCCEEDED(h2) ? v2s : "-");
   appsel_kmt(i, d1->AdapterLuid, umd11, umd11_n);
   if (umd11[0] && wcschr(umd11, L'\\') == NULL) {
      /* Basic Render 报的是裸名 "d3d10warp.dll"（运行时从系统目录装）：补成系统目录全路径再看 PE */
      WCHAR full[MAX_PATH];
      const UINT sl = GetSystemDirectoryW(full, MAX_PATH);
      if (sl > 0 && sl + 1 + wcslen(umd11) < MAX_PATH) {
         full[sl] = L'\\';
         wcscpy(full + sl + 1, umd11);
         wcsncpy(umd11, full, umd11_n - 1);
         umd11[umd11_n - 1] = 0;
      }
   }
   if (umd11[0]) {
      char p8[MAX_PATH * 3];
      wdesc_to_utf8(umd11, p8, sizeof(p8));
      appsel_pe(umd11, pe, sizeof(pe));
      printf("APPSEL-UMDFILE a%d path=\"%s\" %s\n", i, p8, pe);
   }
   for (UINT o = 0; o < 16; o++) {
      IDXGIOutput *out = NULL;
      if (ad->lpVtbl->EnumOutputs(ad, o, &out) != S_OK || out == NULL) {
         if (o == 0) {
            printf("APPSEL-OUTPUT a%d none\n", i);
         }
         break;
      }
      DXGI_OUTPUT_DESC od;
      memset(&od, 0, sizeof(od));
      out->lpVtbl->GetDesc(out, &od);
      char on[96];
      wdesc_to_utf8(od.DeviceName, on, sizeof(on));
      printf("APPSEL-OUTPUT a%d o%u name=\"%s\" desktop=%ld,%ld,%ld,%ld attached=%d rotation=%d\n", i, o, on,
             od.DesktopCoordinates.left, od.DesktopCoordinates.top, od.DesktopCoordinates.right,
             od.DesktopCoordinates.bottom, od.AttachedToDesktop ? 1 : 0, (int)od.Rotation);
      out->lpVtbl->Release(out);
   }
}

/* 一个注册表键下全部值，一行："<tag> <label> 名=值 …"（FL / 版本 / 类型位 / LastSeen 解码） */
static void
appsel_reg_values(HKEY k, const char *tag, const char *label)
{
   printf("%s %s", tag, label);
   for (DWORD i = 0;; i++) {
      WCHAR wn[256];
      DWORD wnl = 256, type = 0;
      static unsigned char data[8192];
      DWORD dl = (DWORD)sizeof(data) - 4;
      const LONG rc = RegEnumValueW(k, i, wn, &wnl, NULL, &type, data, &dl);
      if (rc == ERROR_NO_MORE_ITEMS) {
         break;
      }
      if (rc != ERROR_SUCCESS) {
         printf(" (enum rc=%ld)", (long)rc);
         break;
      }
      char n8[300];
      wdesc_to_utf8(wnl ? wn : L"(default)", n8, sizeof(n8));
      data[dl] = data[dl + 1] = data[dl + 2] = data[dl + 3] = 0;
      if (type == REG_DWORD && dl >= 4) {
         DWORD v;
         memcpy(&v, data, 4);
         if (wcsstr(wn, L"FeatureLevel") != NULL) {
            printf(" %s=0x%lx(%s)", n8, (unsigned long)v, fl_name((D3D_FEATURE_LEVEL)v));
         } else if (wcscmp(wn, L"AdapterType") == 0) {
            char bits[256];
            appsel_typebits(v, bits, sizeof(bits));
            printf(" %s=0x%lx(%s)", n8, (unsigned long)v, bits);
         } else if (wcscmp(wn, L"VendorId") == 0 || wcscmp(wn, L"DeviceId") == 0 || wcscmp(wn, L"AdapterLuid") == 0) {
            printf(" %s=0x%lx", n8, (unsigned long)v);
         } else {
            printf(" %s=%lu", n8, (unsigned long)v);
         }
      } else if (type == REG_QWORD && dl >= 8) {
         unsigned long long q;
         memcpy(&q, data, 8);
         const size_t wl = wcslen(wn);
         if (wl >= 7 && wcscmp(wn + wl - 7, L"Version") == 0) {
            printf(" %s=%u.%u.%u.%u", n8, (unsigned)(q >> 48) & 0xffffu, (unsigned)(q >> 32) & 0xffffu,
                   (unsigned)(q >> 16) & 0xffffu, (unsigned)q & 0xffffu);
         } else if (wcscmp(wn, L"LastSeen") == 0) {
            FILETIME ft;
            SYSTEMTIME st;
            ft.dwLowDateTime = (DWORD)q;
            ft.dwHighDateTime = (DWORD)(q >> 32);
            if (FileTimeToSystemTime(&ft, &st)) {
               printf(" %s=%04u-%02u-%02uT%02u:%02u:%02uZ", n8, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                      st.wSecond);
            } else {
               printf(" %s=%llu", n8, q);
            }
         } else if (wcscmp(wn, L"AdapterLuid") == 0) {
            printf(" %s=0x%llx", n8, q);
         } else {
            printf(" %s=%llu", n8, q);
         }
      } else if (type == REG_SZ || type == REG_EXPAND_SZ || type == REG_MULTI_SZ) {
         char v8[2048];
         WCHAR *w = (WCHAR *)data;
         if (type == REG_MULTI_SZ) {
            const DWORD nw = dl / 2;
            for (DWORD c = 0; c + 1 < nw; c++) {
               if (w[c] == 0) {
                  w[c] = L'|';
               }
            }
         }
         wdesc_to_utf8(w, v8, sizeof(v8));
         printf(" %s=\"%s\"", n8, v8);
      } else {
         printf(" %s=type%lu[%lu]:", n8, (unsigned long)type, (unsigned long)dl);
         for (DWORD c = 0; c < dl && c < 16; c++) {
            printf("%02x", data[c]);
         }
         if (dl > 16) {
            printf("..");
         }
      }
   }
   printf("\n");
}

/* DXGI 适配器缓存（dxgiadaptercache.exe 写）+ 用户 GPU 偏好 */
static void
appsel_dump_cache(void)
{
   HKEY root = NULL, gp = NULL;
   LONG rc = RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\DirectX", 0, KEY_READ | KEY_WOW64_64KEY, &root);
   if (rc != ERROR_SUCCESS) {
      printf("APPSEL-CACHE open HKLM\\SOFTWARE\\Microsoft\\DirectX failed rc=%ld\n", (long)rc);
   } else {
      appsel_reg_values(root, "APPSEL-CACHE", "(root)");
      for (DWORD i = 0;; i++) {
         WCHAR wn[256];
         DWORD wnl = 256;
         if (RegEnumKeyExW(root, i, wn, &wnl, NULL, NULL, NULL, NULL) != ERROR_SUCCESS) {
            break;
         }
         HKEY sub = NULL;
         if (RegOpenKeyExW(root, wn, 0, KEY_READ | KEY_WOW64_64KEY, &sub) == ERROR_SUCCESS) {
            char n8[300];
            wdesc_to_utf8(wn, n8, sizeof(n8));
            appsel_reg_values(sub, "APPSEL-CACHE", n8);
            RegCloseKey(sub);
         }
      }
      RegCloseKey(root);
   }
   rc = RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\DirectX\\UserGpuPreferences", 0, KEY_READ, &gp);
   if (rc != ERROR_SUCCESS) {
      printf("APPSEL-GPUPREF none (rc=%ld)\n", (long)rc);
   } else {
      appsel_reg_values(gp, "APPSEL-GPUPREF", "HKCU");
      RegCloseKey(gp);
   }
}

/* APPSEL-PROC：编译架构 + 本机架构。x64 版运行在 ARM64 上 = x64 仿真进程（不是 WOW64，IsWow64Process2 的进程架构报
 * none）：这种进程只装得进 x64 / ARM64EC / ARM64X 映像，纯 ARM64 的 UMD 装不进来。 */
static void
appsel_proc_line(void)
{
   typedef BOOL(WINAPI * PFN_ISWOW64PROCESS2)(HANDLE, USHORT *, USHORT *);
#if defined(_M_ARM64EC)
   const char *build = "arm64ec";
#elif defined(_M_ARM64)
   const char *build = "arm64";
#elif defined(_M_X64)
   const char *build = "x64";
#elif defined(_M_IX86)
   const char *build = "x86";
#else
   const char *build = "?";
#endif
   USHORT pm = 0, nm = 0;
   char exe[MAX_PATH] = "?";
   const char *base = exe;
   PFN_ISWOW64PROCESS2 iw2 =
      (PFN_ISWOW64PROCESS2)(void *)(uintptr_t)GetProcAddress(GetModuleHandleA("kernel32.dll"), "IsWow64Process2");
   if (iw2 == NULL || !iw2(GetCurrentProcess(), &pm, &nm)) {
      nm = 0;
   }
   GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe));
   for (const char *p = exe; *p; ++p) {
      if (*p == '\\' || *p == '/') {
         base = p + 1;
      }
   }
   const int emu = strcmp(build, "x64") == 0 && nm == IMAGE_FILE_MACHINE_ARM64;
   /* x86 进程在 ARM64 上走 WoW64，D3D 运行时读 UserModeDriverNameWow，仅装得进 x86 映像 */
   const int wow = strcmp(build, "x86") == 0 && pm == IMAGE_FILE_MACHINE_I386;
   printf("APPSEL-PROC pid=%lu exe=%s build=%s native=%s wow64=%s%s\n", (unsigned long)GetCurrentProcessId(), base, build,
          appsel_machine(nm), pm ? appsel_machine(pm) : "no",
          emu ? " (x64 emulation on ARM64: only x64 / ARM64EC / ARM64X DLLs load in this process)"
          : wow ? " (WoW64 x86: the D3D runtime reads UserModeDriverNameWow; only x86 DLLs load in this process)" : "");
}

/* -appsel（父进程）：列出 → 逐项起子进程 → 汇总 */
static int
run_appsel(void)
{
   IDXGIFactory1 *f = NULL;
   IDXGIAdapter1 *ads[APPSEL_MAX_AD];
   DXGI_ADAPTER_DESC1 descs[APPSEL_MAX_AD];
   char names[APPSEL_MAX_AD][160];
   static WCHAR umd11[APPSEL_MAX_AD][MAX_PATH];
   static char out[16384];

   g_step = "appsel: list";
   appsel_proc_line();
   const int n_ad = appsel_enum(&f, ads, descs);
   if (f == NULL) {
      printf("ERROR: CreateDXGIFactory1 failed\n");
      result(EXIT_DXGI, "none");
      return EXIT_DXGI;
   }
   for (int i = 0; i < n_ad; i++) {
      wdesc_to_utf8(descs[i].Description, names[i], sizeof(names[i]));
      appsel_list_adapter(i, ads[i], &descs[i], umd11[i], MAX_PATH);
   }

   g_step = "appsel: gpu preference order";
   printf("APPSEL-ORDER enum1:");
   for (int i = 0; i < n_ad; i++) {
      printf(" a%d", i);
   }
   printf("\n");
   {
      static const struct {
         DXGI_GPU_PREFERENCE p;
         const char *n;
      } prefs[] = { { DXGI_GPU_PREFERENCE_UNSPECIFIED, "unspecified" },
                    { DXGI_GPU_PREFERENCE_MINIMUM_POWER, "minimum_power" },
                    { DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, "high_performance" } };
      IDXGIFactory6 *f6 = NULL;
      if (SUCCEEDED(f->lpVtbl->QueryInterface(f, &IID_IDXGIFactory6, (void **)&f6)) && f6 != NULL) {
         for (unsigned p = 0; p < sizeof(prefs) / sizeof(prefs[0]); p++) {
            printf("APPSEL-ORDER %s:", prefs[p].n);
            for (UINT i = 0; i < APPSEL_MAX_AD; i++) {
               IDXGIAdapter1 *a = NULL;
               if (f6->lpVtbl->EnumAdapterByGpuPreference(f6, i, prefs[p].p, &IID_IDXGIAdapter1, (void **)&a) != S_OK ||
                   a == NULL) {
                  break;
               }
               DXGI_ADAPTER_DESC1 d;
               memset(&d, 0, sizeof(d));
               a->lpVtbl->GetDesc1(a, &d);
               const int di = appsel_luid_idx(descs, n_ad, d.AdapterLuid);
               if (di >= 0) {
                  printf(" a%d", di);
               } else {
                  printf(" ?(%08x:%08x)", (unsigned)d.AdapterLuid.HighPart, (unsigned)d.AdapterLuid.LowPart);
               }
               a->lpVtbl->Release(a);
            }
            printf("\n");
         }
         f6->lpVtbl->Release(f6);
      } else {
         printf("APPSEL-ORDER IDXGIFactory6 not available\n");
      }
   }

   g_step = "appsel: adapter cache";
   appsel_dump_cache();
   printf("APPSEL-LISTING umd=%d warp=%d (modules already in this process after the listing)\n", umd_loaded_any(),
          GetModuleHandleA("d3d10warp.dll") != NULL);

   /* 只对我们的 UMD：本进程直接装一次（x64 仿真进程装纯 ARM64 DLL 应回 ERROR_BAD_EXE_FORMAT = 193） */
   g_step = "appsel: umd LoadLibrary";
   for (int i = 0; i < n_ad; i++) {
      char b8[MAX_PATH], p8[MAX_PATH * 3];
      int dup = 0;
      if (umd11[i][0] == 0) {
         continue;
      }
      wbase_utf8(umd11[i], b8, sizeof(b8));
      if (!is_umd_basename(b8)) { /* 三个名字都认 */
         continue;
      }
      for (int j = 0; j < i && !dup; j++) {
         dup = _wcsicmp(umd11[i], umd11[j]) == 0;
      }
      if (dup) {
         continue;
      }
      wdesc_to_utf8(umd11[i], p8, sizeof(p8));
      SetLastError(0);
      HMODULE m = LoadLibraryExW(umd11[i], NULL, 0);
      const DWORD e = GetLastError();
      if (m != NULL) {
         printf("APPSEL-UMDLOAD a%d path=\"%s\" load=ok\n", i, p8);
         FreeLibrary(m);
      } else {
         printf("APPSEL-UMDLOAD a%d path=\"%s\" load=err=%lu%s\n", i, p8, (unsigned long)e,
                e == ERROR_BAD_EXE_FORMAT ? " (ERROR_BAD_EXE_FORMAT: image machine not loadable in this process)" : "");
      }
   }

   const int n_items = APPSEL_FIXED + 2 * n_ad;
   int ran = 0, bad = 0, hr_ok = 0, umd_n = 0, warp_n = 0, on_rk = 0;
   printf("APPSEL-ITEMS %d (each item runs in its own child process: <this exe> -appsel-one <n>)\n", n_items);
   for (int n = 0; n < n_items; n++) {
      appsel_item_t it;
      char args[48], desc[160], kv[48], key[1024];
      DWORD code = 0, gle = 0;
      int to = 0, have_key = 0;
      appsel_item(n, n_ad, &it);
      appsel_desc(&it, it.kind == AS_D3D11_ADAPTER ? &descs[it.adapter].AdapterLuid : NULL, desc, sizeof(desc));
      snprintf(args, sizeof(args), "-appsel-one %d", n);
      g_step = "appsel: child";
      const int rc = spawn_child(args, NULL, out, sizeof(out), &code, &to, &gle, 1);
      if (rc == 0) {
         const char *p = out;
         while (p != NULL && *p) {
            const char *nl = strchr(p, '\n');
            size_t len = nl ? (size_t)(nl - p) : strlen(p);
            if (len > 0 && p[len - 1] == '\r') {
               len--;
            }
            if (len > 0) {
               if (strncmp(p, "APPSEL n=", 9) == 0) {
                  printf("%.*s\n", (int)len, p);
                  snprintf(key, sizeof(key), "%.*s", (int)len, p);
                  have_key = 1;
               } else {
                  printf("    child: %.*s\n", (int)len, p);
               }
            }
            p = nl ? nl + 1 : NULL;
         }
      }
      if (rc != 0 || to || code != 0 || !have_key) {
         ++bad;
         printf("APPSEL n=%d %s hr=child_%s exit=0x%lx gle=%lu\n", n, desc,
                rc != 0 ? "spawn_failed" : to ? "timeout" : !have_key ? "noline" : "exit", (unsigned long)code,
                (unsigned long)gle);
         continue;
      }
      ++ran;
      share_kv(key, "hr", kv, sizeof(kv), "?");
      if (kv[0] == '0' && kv[1] == 'x' && strtoul(kv, NULL, 16) < 0x80000000ul) {
         ++hr_ok;
      }
      share_kv(key, "umd", kv, sizeof(kv), "0");
      umd_n += kv[0] == '1';
      share_kv(key, "warp", kv, sizeof(kv), "0");
      warp_n += kv[0] == '1';
      share_kv(key, "dev", kv, sizeof(kv), "-");
      if (kv[0] == 'a') {
         const int di = atoi(kv + 1);
         if (di >= 0 && di < n_ad && ci_contains(names[di], "RK3588")) {
            ++on_rk;
         }
      }
   }
   printf("APPSEL-SUMMARY items=%d ran=%d child_failed=%d hr_ok=%d umd_loaded=%d warp_loaded=%d dev_on_rk3588=%d\n",
          n_items, ran, bad, hr_ok, umd_n, warp_n, on_rk);
   appsel_unenum(f, ads, n_ad);
   g_pass = ran;
   g_fail = bad;
   snprintf(g_adapter, sizeof(g_adapter), "(appsel)");
   result(bad ? EXIT_FAIL : EXIT_PASS, "none");
   return bad ? EXIT_FAIL : EXIT_PASS;
}


/* ---- -offer：DXGI 让出 / 收回探针 ---------------------------------------------------------------- */

#define OFFER_DIM 2048u /* 2048x2048 B8G8R8A8 = 16 MiB */
#define OFFER_MIB 16u

typedef struct {
   ID3D11Device *dev;
   ID3D11DeviceContext *ctx;
   IDXGIDevice2 *dx2;    /* QI 不到 = NULL（记录，不崩） */
   IDXGIDevice4 *dx4;
   ID3D11Texture2D *stg; /* 图样源：staging，Map(WRITE) 填一次、每次改写复用 */
   unsigned char *src;   /* 紧凑图样（OFFER_DIM^2 × 4 B） */
} offer_kit;

/* 确定性图样：逐像素由坐标算出，读回时重算，不依赖另一张纹理的内容 */
static void
offer_px(unsigned char *px, unsigned x, unsigned y)
{
   px[0] = (unsigned char)((x * 7u + y * 13u) & 0xFFu);
   px[1] = (unsigned char)((x * 3u + y * 5u + 0x40u) & 0xFFu);
   px[2] = (unsigned char)((x ^ y) & 0xFFu);
   px[3] = 0xFFu;
}

static ID3D11Texture2D *
offer_new_tex(offer_kit *k, D3D11_USAGE usage, UINT bind, UINT cpu, UINT misc, const D3D11_SUBRESOURCE_DATA *init)
{
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = OFFER_DIM;
   td.Height = OFFER_DIM;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = usage;
   td.BindFlags = bind;
   td.CPUAccessFlags = cpu;
   td.MiscFlags = misc;
   ID3D11Texture2D *tex = NULL;
   const HRESULT hr = k->dev->lpVtbl->CreateTexture2D(k->dev, &td, init, &tex);
   if (FAILED(hr) || tex == NULL) {
      printf("\n    -offer: CreateTexture2D(%ux%u, usage %d, bind 0x%x) failed hr=0x%08lx", OFFER_DIM, OFFER_DIM,
             (int)usage, bind, (unsigned long)hr);
      return NULL;
   }
   return tex;
}

/* staging 图样 → tex，并等 GPU 做完（EVENT 查询；退路是 staging 读回） */
static int
offer_fill(offer_kit *k, ID3D11Texture2D *tex)
{
   D3D11_MAPPED_SUBRESOURCE m;
   memset(&m, 0, sizeof(m));
   const HRESULT hr = k->ctx->lpVtbl->Map(k->ctx, (ID3D11Resource *)k->stg, 0, D3D11_MAP_WRITE, 0, &m);
   if (FAILED(hr) || m.pData == NULL) {
      printf("\n    -offer: Map(staging, WRITE) failed hr=0x%08lx", (unsigned long)hr);
      return 0;
   }
   for (unsigned y = 0; y < OFFER_DIM; y++) {
      memcpy((unsigned char *)m.pData + (size_t)y * m.RowPitch, k->src + (size_t)y * OFFER_DIM * 4,
             (size_t)OFFER_DIM * 4);
   }
   k->ctx->lpVtbl->Unmap(k->ctx, (ID3D11Resource *)k->stg, 0);
   k->ctx->lpVtbl->CopyResource(k->ctx, (ID3D11Resource *)tex, (ID3D11Resource *)k->stg);
   const char *how = "?";
   if (!wait_gpu_done(k->dev, k->ctx, tex, &how)) {
      printf("\n    -offer: wait after fill failed (%s)", how);
      return 0;
   }
   return 1;
}

/* 1 = 与图样逐字节相同，0 = 不同（打出首个坏像素），-1 = 读回失败 */
static int
offer_compare(offer_kit *k, ID3D11Texture2D *tex, const char *tag)
{
   unsigned w = 0, h = 0;
   unsigned char *img = snap_rgba(k->dev, k->ctx, tex, &w, &h);
   if (img == NULL) {
      return -1;
   }
   unsigned bad = 0, bx = 0, by = 0;
   unsigned char got0[4] = { 0, 0, 0, 0 }, want0[4] = { 0, 0, 0, 0 };
   for (unsigned y = 0; y < h; y++) {
      for (unsigned x = 0; x < w; x++) {
         unsigned char want[4];
         offer_px(want, x, y);
         const unsigned char *p = img + (size_t)y * w * 4 + (size_t)x * 4;
         if (memcmp(p, want, 4) != 0) {
            if (bad == 0) {
               bx = x;
               by = y;
               memcpy(got0, p, 4);
               memcpy(want0, want, 4);
            }
            bad++;
         }
      }
   }
   free(img);
   if (bad != 0) {
      printf("\n    %s: %u of %u px differ; first (%u,%u) got %u,%u,%u,%u want %u,%u,%u,%u", tag, bad, w * h, bx,
             by, got0[0], got0[1], got0[2], got0[3], want0[0], want0[1], want0[2], want0[3]);
      return 0;
   }
   return 1;
}

static const char *
offer_result_name(DXGI_RECLAIM_RESOURCE_RESULTS r)
{
   switch (r) {
   case DXGI_RECLAIM_RESOURCE_RESULT_OK:
      return "ok";
   case DXGI_RECLAIM_RESOURCE_RESULT_DISCARDED:
      return "discarded";
   case DXGI_RECLAIM_RESOURCE_RESULT_NOT_COMMITTED:
      return "not_committed";
   }
   return "unknown";
}

/* 一组让出 + 收回 + 读回。api=2 走 IDXGIDevice2（pDiscarded = BOOL），api=4 走 IDXGIDevice4
 *（结果 = 三态枚举）。报丢弃（或 NOT_COMMITTED）时不比旧内容：重写图样、等 GPU、再读回。 */
static void
offer_round(offer_kit *k, const char *name, int api, UINT flags, ID3D11Texture2D *tex)
{
   IDXGIResource *res = NULL;
   HRESULT hro = E_NOINTERFACE, hrr = E_NOINTERFACE;
   BOOL discarded = FALSE;
   DXGI_RECLAIM_RESOURCE_RESULTS rr = DXGI_RECLAIM_RESOURCE_RESULT_OK;
   int have_discarded = 0, have_rr = 0;

   if (tex != NULL && SUCCEEDED(tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&res))) {
      if (api == 2 && k->dx2 != NULL) {
         hro = k->dx2->lpVtbl->OfferResources(k->dx2, 1, &res, DXGI_OFFER_RESOURCE_PRIORITY_LOW);
         if (SUCCEEDED(hro)) {
            hrr = k->dx2->lpVtbl->ReclaimResources(k->dx2, 1, &res, &discarded);
            have_discarded = SUCCEEDED(hrr);
         }
      } else if (api == 4 && k->dx4 != NULL) {
         hro = k->dx4->lpVtbl->OfferResources1(k->dx4, 1, &res, DXGI_OFFER_RESOURCE_PRIORITY_LOW, flags);
         if (SUCCEEDED(hro)) {
            hrr = k->dx4->lpVtbl->ReclaimResources1(k->dx4, 1, &res, &rr);
            have_rr = SUCCEEDED(hrr);
         }
      }
   }

   const int dropped = (api == 2) ? (have_discarded && discarded)
                                  : (have_rr && rr != DXGI_RECLAIM_RESOURCE_RESULT_OK);
   const char *rb = "skipped";
   if (res != NULL && SUCCEEDED(hro) && SUCCEEDED(hrr)) {
      if (dropped) {
         if (offer_fill(k, tex)) {
            const int m = offer_compare(k, tex, name);
            rb = m == 1 ? "rewrite-ok" : m == 0 ? "rewrite-mismatch" : "rewrite-failed";
         } else {
            rb = "rewrite-failed";
         }
      } else {
         const int m = offer_compare(k, tex, name);
         rb = m == 1 ? "match" : m == 0 ? "mismatch" : "readback-failed";
      }
   }
   printf("\n    %-16s offer=0x%08lx reclaim=0x%08lx discarded=%-5s result=%-13s readback=%s", name,
          (unsigned long)hro, (unsigned long)hrr, have_discarded ? (discarded ? "TRUE" : "FALSE") : "n/a",
          have_rr ? offer_result_name(rr) : "n/a", rb);
   if (res != NULL) {
      res->lpVtbl->Release(res);
   }
}

/* 反例：映射中的资源 / 不可变资源。让出按预期应失败（HRESULT 是记录，不判 FAIL）。 */
static void
offer_negative(offer_kit *k, const char *name, int api, ID3D11Texture2D *tex, int ready)
{
   IDXGIResource *res = NULL;
   HRESULT hr = E_NOINTERFACE;
   if (ready && tex != NULL && SUCCEEDED(tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&res))) {
      if (api == 2 && k->dx2 != NULL) {
         hr = k->dx2->lpVtbl->OfferResources(k->dx2, 1, &res, DXGI_OFFER_RESOURCE_PRIORITY_LOW);
      } else if (api == 4 && k->dx4 != NULL) {
         hr = k->dx4->lpVtbl->OfferResources1(k->dx4, 1, &res, DXGI_OFFER_RESOURCE_PRIORITY_LOW, 0);
      }
   }
   printf("\n    %-16s offer=0x%08lx reclaim=n/a discarded=n/a result=n/a readback=n/a", name, (unsigned long)hr);
   if (res != NULL) {
      res->lpVtbl->Release(res);
   }
}

/* 压力：先让出一张图样纹理，再建 ceil(MiB/16) 张 16 MiB 渲染目标并逐张清屏（逼运行时就地提交），
 * 然后收回、等 GPU、读回。压力块全部释放后才返回。 */
static void
offer_pressure(offer_kit *k, unsigned mib)
{
   if (mib == 0) {
      printf("\n    %-16s pressure=0 MiB (no -pressure): not run", "offer2_pressure");
      return;
   }
   ID3D11Texture2D *tex = offer_new_tex(k, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0, NULL);
   if (tex != NULL && !offer_fill(k, tex)) {
      tex->lpVtbl->Release(tex);
      tex = NULL;
   }
   if (tex == NULL) {
      printf("\n    %-16s pressure=%u MiB: texture setup failed, not run", "offer2_pressure", mib);
      return;
   }

   IDXGIResource *res = NULL;
   HRESULT hro = E_NOINTERFACE, hrr = E_NOINTERFACE;
   BOOL discarded = FALSE;
   if (k->dx2 != NULL && SUCCEEDED(tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource, (void **)&res))) {
      hro = k->dx2->lpVtbl->OfferResources(k->dx2, 1, &res, DXGI_OFFER_RESOURCE_PRIORITY_LOW);
   }
   const unsigned want = (mib + OFFER_MIB - 1) / OFFER_MIB;
   ID3D11Texture2D **hold = want ? calloc(want, sizeof(*hold)) : NULL;
   unsigned made = 0;
   if (hold != NULL && SUCCEEDED(hro)) {
      for (unsigned i = 0; i < want; i++) {
         ID3D11Texture2D *b = offer_new_tex(k, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0, NULL);
         if (b == NULL) {
            break;
         }
         D3D11_RENDER_TARGET_VIEW_DESC rd;
         memset(&rd, 0, sizeof(rd));
         rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
         rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
         ID3D11RenderTargetView *rtv = NULL;
         if (SUCCEEDED(k->dev->lpVtbl->CreateRenderTargetView(k->dev, (ID3D11Resource *)b, &rd, &rtv)) &&
             rtv != NULL) {
            const FLOAT c[4] = { (FLOAT)(i & 0xFFu) / 255.0f, 0.25f, 0.5f, 1.0f };
            k->ctx->lpVtbl->ClearRenderTargetView(k->ctx, rtv, c);
            rtv->lpVtbl->Release(rtv);
         }
         hold[made++] = b;
      }
      if (made != 0) { /* 等清屏提交完，压力才落在显存上 */
         const char *how = "?";
         if (!wait_gpu_done(k->dev, k->ctx, hold[made - 1], &how)) {
            printf("\n    -offer: wait after pressure clears failed (%s)", how);
         }
      }
   }
   if (res != NULL && SUCCEEDED(hro)) {
      hrr = k->dx2->lpVtbl->ReclaimResources(k->dx2, 1, &res, &discarded);
   }

   const char *rb = "skipped";
   if (res != NULL && SUCCEEDED(hro) && SUCCEEDED(hrr)) {
      if (discarded) {
         if (offer_fill(k, tex)) {
            const int m = offer_compare(k, tex, "offer2_pressure");
            rb = m == 1 ? "rewrite-ok" : m == 0 ? "rewrite-mismatch" : "rewrite-failed";
         } else {
            rb = "rewrite-failed";
         }
      } else {
         const int m = offer_compare(k, tex, "offer2_pressure");
         rb = m == 1 ? "match" : m == 0 ? "mismatch" : "readback-failed";
      }
   }
   printf("\n    %-16s pressure=%u MiB blocks=%u/%u offer=0x%08lx reclaim=0x%08lx discarded=%-5s readback=%s",
          "offer2_pressure", mib, made, want, (unsigned long)hro, (unsigned long)hrr,
          SUCCEEDED(hrr) ? (discarded ? "TRUE" : "FALSE") : "n/a", rb);

   for (unsigned i = 0; i < made; i++) {
      hold[i]->lpVtbl->Release(hold[i]);
   }
   free(hold);
   if (res != NULL) {
      res->lpVtbl->Release(res);
   }
   tex->lpVtbl->Release(tex);
}

static void
run_offer(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   offer_kit k;
   memset(&k, 0, sizeof(k));
   k.dev = dev;
   k.ctx = ctx;

   step_begin("offer (DXGI offer/reclaim)");
   const HRESULT h2 = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice2, (void **)&k.dx2);
   const HRESULT h4 = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice4, (void **)&k.dx4);
   printf("\n    interfaces: IDXGIDevice2 hr=0x%08lx%s, IDXGIDevice4 hr=0x%08lx%s", (unsigned long)h2,
          k.dx2 ? "" : " (E_NOINTERFACE: -offer2 cases cannot run)", (unsigned long)h4,
          k.dx4 ? "" : " (E_NOINTERFACE: -offer1 cases cannot run)");

   k.stg = offer_new_tex(&k, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_WRITE, 0, NULL);
   k.src = malloc((size_t)OFFER_DIM * OFFER_DIM * 4);
   if (k.src != NULL) {
      for (unsigned y = 0; y < OFFER_DIM; y++) {
         for (unsigned x = 0; x < OFFER_DIM; x++) {
            offer_px(k.src + ((size_t)y * OFFER_DIM + x) * 4, x, y);
         }
      }
   } else {
      printf("\n    -offer: malloc(%u MiB) for the pattern failed", OFFER_MIB);
   }

   ID3D11Texture2D *t2 = NULL, *t4 = NULL, *tdc = NULL;
   if (k.stg != NULL && k.src != NULL) {
      t2 = offer_new_tex(&k, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0, NULL);
      t4 = offer_new_tex(&k, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0, NULL);
      tdc = offer_new_tex(&k, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0, NULL);
      if (t2 != NULL && !offer_fill(&k, t2)) {
         t2->lpVtbl->Release(t2);
         t2 = NULL;
      }
      if (t4 != NULL && !offer_fill(&k, t4)) {
         t4->lpVtbl->Release(t4);
         t4 = NULL;
      }
      if (tdc != NULL && !offer_fill(&k, tdc)) {
         tdc->lpVtbl->Release(tdc);
         tdc = NULL;
      }
   }
   if (t2 != NULL && t4 != NULL && tdc != NULL) {
      offer_round(&k, "offer2_basic", 2, 0, t2);
      offer_round(&k, "offer1_basic", 4, 0, t4);
      offer_round(&k, "offer1_decommit", 4, DXGI_OFFER_RESOURCE_FLAG_ALLOW_DECOMMIT, tdc);
   } else {
      printf("\n    offer2_basic / offer1_basic / offer1_decommit: texture setup failed, not run");
   }

   /* 反例 1：DYNAMIC 资源保持 Map(WRITE_DISCARD) 的状态去让出 */
   ID3D11Texture2D *tmap = k.stg != NULL ? offer_new_tex(&k, D3D11_USAGE_DYNAMIC, D3D11_BIND_SHADER_RESOURCE,
                                                          D3D11_CPU_ACCESS_WRITE, 0, NULL)
                                          : NULL;
   D3D11_MAPPED_SUBRESOURCE m;
   memset(&m, 0, sizeof(m));
   HRESULT hm = E_FAIL;
   if (tmap != NULL) {
      hm = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)tmap, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
   }
   offer_negative(&k, "offer2_mapped", 2, tmap, SUCCEEDED(hm));
   if (tmap != NULL) {
      if (SUCCEEDED(hm)) {
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)tmap, 0);
      }
      tmap->lpVtbl->Release(tmap);
      tmap = NULL;
   }

   /* 反例 2：IMMUTABLE 资源 */
   D3D11_SUBRESOURCE_DATA init;
   memset(&init, 0, sizeof(init));
   init.pSysMem = k.src;
   init.SysMemPitch = OFFER_DIM * 4;
   ID3D11Texture2D *timm = k.src != NULL
      ? offer_new_tex(&k, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0, &init)
      : NULL;
   offer_negative(&k, "offer2_immutable", 2, timm, timm != NULL);

   offer_pressure(&k, g_offer_pressure_mib);

   const int ran = k.dx2 != NULL && k.dx4 != NULL && k.stg != NULL && k.src != NULL && t2 != NULL && t4 != NULL &&
                   tdc != NULL;
   if (ran) {
      step_ok();
   } else {
      step_fail("offer infrastructure incomplete (interfaces / textures / pattern)");
   }
   count(ran, "offer_ran");

   FL_REL(timm);
   FL_REL(tmap);
   FL_REL(tdc);
   FL_REL(t4);
   FL_REL(t2);
   FL_REL(k.stg);
   FL_REL(k.dx4);
   FL_REL(k.dx2);
   free(k.src);
}


/* ---- -presentcaps：零拷贝两条路的能力探针 --------------------------------------------------------- */

#define PCAPS_W 1920u
#define PCAPS_H 1080u
#define PCAPS_COPIES 20u

/* IID_IPresentationFactory [SDK: um/presentation.h 的 MIDL_INTERFACE("8FB37B58-1D74-4F64-A49C-1F97A80A2EC0")]。
 * presentation.h 只给 EXTERN_C 声明，GUID 由这里定（initguid.h 已在最前，DEFINE_GUID 即定义） */
DEFINE_GUID(PCAPS_IID_IPresentationFactory, 0x8fb37b58, 0x1d74, 0x4f64, 0xa4, 0x9c, 0x1f, 0x97, 0xa8, 0x0a, 0x2e, 0xc0);

/* 一次 CopyResource + EVENT 查询等完成（End → Flush → 轮询 GetData）。计时 = 拷贝到查询完成（含轮询里的
 * 提交与 GPU 等待），这是"拷贝何时真的做完"。5 s 作为最后的处理：卡住的查询不拖到看门狗。回耗时 ms；查询建不成 /
 * 出错时 *hrq 带原因、超时时 *hrq = S_FALSE（查询一直 pending，调用方据此打 timeout）、回 -1.0（该次不计入统计） */
static double
pcaps_copy_once(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *dst, ID3D11Texture2D *src, HRESULT *hrq)
{
   D3D11_QUERY_DESC qd;
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_EVENT;
   ID3D11Query *q = NULL;
   *hrq = S_OK;
   if (FAILED(dev->lpVtbl->CreateQuery(dev, &qd, &q)) || q == NULL) {
      *hrq = E_FAIL;
      return -1.0;
   }
   LARGE_INTEGER t0, t1;
   QueryPerformanceCounter(&t0);
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)dst, (ID3D11Resource *)src);
   ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)q);
   ctx->lpVtbl->Flush(ctx);
   HRESULT hr = S_FALSE;
   for (;;) {
      BOOL done = FALSE;
      hr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)q, &done, sizeof(done), 0);
      if (hr != S_FALSE) {
         break; /* S_OK = 拷贝完成；其它 = 查询出错，打原因后继续 */
      }
      QueryPerformanceCounter(&t1);
      const double ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
      if (ms > 5000.0) {
         break;
      }
      /* 前 ~2 ms 用 SwitchToThread 自旋：Sleep(1) 被系统节拍量化（无 timeBeginPeriod 时一次睡 12~16 ms），
       * 亚毫秒完成的拷贝会被记成一个节拍。自旋不睡时钟；超 2 ms 才回落 Sleep(1) 让出 CPU。
       * 节拍本身由调用方在计时段用 timeBeginPeriod(1) 收紧（WARP 的 EVENT 查询要等下个节拍才完成）。 */
      if (ms < 2.0) {
         SwitchToThread();
      } else {
         Sleep(1);
      }
   }
   QueryPerformanceCounter(&t1);
   q->lpVtbl->Release(q);
   if (hr != S_OK) {
      *hrq = hr;
      return -1.0;
   }
   return (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
}

/* 直接翻转与独立翻转的两项内核查询、输出的硬件合成标志。
 * 只记录、不判失败。适配器按本设备适配器的 LUID 经 D3DKMTOpenAdapterFromLuid 打开（-appsel 同法），用完关掉。 */
static void
pcaps_flip_caps(IDXGIAdapter *ad)
{
   DXGI_ADAPTER_DESC ds;
   D3DKMT_OPENADAPTERFROMLUID oa;
   NTSTATUS sto = 0;
   memset(&ds, 0, sizeof(ds));
   memset(&oa, 0, sizeof(oa));
   const HRESULT hd = ad != NULL ? ad->lpVtbl->GetDesc(ad, &ds) : E_POINTER;
   if (SUCCEEDED(hd)) {
      oa.AdapterLuid = ds.AdapterLuid;
      sto = D3DKMTOpenAdapterFromLuid(&oa);
   }

   /* 两个结构都是 { BOOL Supported; }，分开声明以对上头文件里的类型
    * [SDK: shared/d3dkmthk.h 的 D3DKMT_DIRECTFLIP_SUPPORT、D3DKMT_INDEPENDENTFLIP_SUPPORT] */
   D3DKMT_DIRECTFLIP_SUPPORT dfs;
   D3DKMT_INDEPENDENTFLIP_SUPPORT ifs;
   memset(&dfs, 0, sizeof(dfs));
   memset(&ifs, 0, sizeof(ifs));
   if (FAILED(hd)) {
      printf("\n    %-13s GetDesc=0x%08lx Supported=n/a", "qai_dflip", (unsigned long)hd);
      printf("\n    %-13s GetDesc=0x%08lx Supported=n/a", "qai_iflip", (unsigned long)hd);
   } else if (sto != 0) {
      printf("\n    %-13s D3DKMTOpenAdapterFromLuid=0x%08lx Supported=n/a", "qai_dflip", (unsigned long)sto);
      printf("\n    %-13s D3DKMTOpenAdapterFromLuid=0x%08lx Supported=n/a", "qai_iflip", (unsigned long)sto);
   } else {
      const NTSTATUS s19 = appsel_qai(oa.hAdapter, KMTQAITYPE_DIRECTFLIP_SUPPORT, &dfs, (UINT)sizeof(dfs));
      const NTSTATUS s28 = appsel_qai(oa.hAdapter, KMTQAITYPE_INDEPENDENTFLIP_SUPPORT, &ifs, (UINT)sizeof(ifs));
      if (s19 == 0) {
         printf("\n    %-13s QueryAdapterInfo(type 19 DIRECTFLIP_SUPPORT)=0x%08lx Supported=%d", "qai_dflip",
                (unsigned long)s19, (int)dfs.Supported);
      } else {
         printf("\n    %-13s QueryAdapterInfo(type 19 DIRECTFLIP_SUPPORT)=0x%08lx Supported=n/a", "qai_dflip",
                (unsigned long)s19);
      }
      if (s28 == 0) {
         printf("\n    %-13s QueryAdapterInfo(type 28 INDEPENDENTFLIP_SUPPORT)=0x%08lx Supported=%d", "qai_iflip",
                (unsigned long)s28, (int)ifs.Supported);
      } else {
         printf("\n    %-13s QueryAdapterInfo(type 28 INDEPENDENTFLIP_SUPPORT)=0x%08lx Supported=n/a", "qai_iflip",
                (unsigned long)s28);
      }
      D3DKMT_CLOSEADAPTER ca;
      ca.hAdapter = oa.hAdapter;
      D3DKMTCloseAdapter(&ca);
   }

   /* 硬件合成标志是每个输出一份；只渲染的适配器（WARP、旧显示路径上的本适配器）没有输出 */
   UINT nout = 0;
   while (ad != NULL && nout < 8u) {
      IDXGIOutput *out = NULL;
      if (ad->lpVtbl->EnumOutputs(ad, nout, &out) != S_OK || out == NULL) {
         break;
      }
      out->lpVtbl->Release(out);
      nout++;
   }
   printf("\n    %-13s outputs=%u", "hwcomp", nout);
   if (nout == 0) {
      printf(" CheckHardwareCompositionSupport=n/a (adapter has no outputs)");
   }
   for (UINT o = 0; o < nout; o++) {
      IDXGIOutput *out = NULL;
      IDXGIOutput6 *o6 = NULL;
      if (ad->lpVtbl->EnumOutputs(ad, o, &out) != S_OK || out == NULL) {
         printf(" o%u=gone", o);
         continue;
      }
      const HRESULT hq = out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput6, (void **)&o6);
      if (FAILED(hq) || o6 == NULL) {
         printf(" o%u IDXGIOutput6=0x%08lx flags=n/a", o, (unsigned long)hq);
      } else {
         UINT fl = 0;
         const HRESULT hc = o6->lpVtbl->CheckHardwareCompositionSupport(o6, &fl);
         if (SUCCEEDED(hc)) {
            printf(" o%u CheckHardwareCompositionSupport=0x%08lx flags=0x%x(fullscreen=%u windowed=%u cursor_stretched=%u)",
                   o, (unsigned long)hc, fl, (fl & DXGI_HARDWARE_COMPOSITION_SUPPORT_FLAG_FULLSCREEN) ? 1u : 0u,
                   (fl & DXGI_HARDWARE_COMPOSITION_SUPPORT_FLAG_WINDOWED) ? 1u : 0u,
                   (fl & DXGI_HARDWARE_COMPOSITION_SUPPORT_FLAG_CURSOR_STRETCHED) ? 1u : 0u);
         } else {
            printf(" o%u CheckHardwareCompositionSupport=0x%08lx flags=n/a", o, (unsigned long)hc);
         }
         o6->lpVtbl->Release(o6);
      }
      out->lpVtbl->Release(out);
   }
}

static void
run_presentcaps(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   step_begin("presentcaps (zero-copy caps)");

   /* ① 合成交换链缓冲的共享句柄（只记录，不判失败）。取工厂走 dev → adapter → factory2（-dcomp 同款），
    * 不复用 main 的 factory1：本函数只拿得到设备。 */
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   IDXGIFactory2 *fac2 = NULL;
   IDXGISwapChain1 *sc1 = NULL;
   HRESULT hsc = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hsc) && dxdev != NULL) {
      hsc = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hsc) && ad != NULL) {
      hsc = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (SUCCEEDED(hsc) && fac != NULL) {
      hsc = fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory2, (void **)&fac2);
   }
   if (SUCCEEDED(hsc) && fac2 != NULL) {
      DXGI_SWAP_CHAIN_DESC1 d1;
      memset(&d1, 0, sizeof(d1));
      d1.Width = PCAPS_W; /* 真实尺寸，GetSharedHandle 的结果对 A′ 才有代表性 */
      d1.Height = PCAPS_H;
      d1.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      d1.SampleDesc.Count = 1;
      d1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      d1.BufferCount = 2;
      d1.Scaling = DXGI_SCALING_STRETCH; /* 合成交换链只收 STRETCH（-dcomp 同） */
      d1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
      d1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      hsc = fac2->lpVtbl->CreateSwapChainForComposition(fac2, (IUnknown *)dev, &d1, NULL, &sc1);
   }
   printf("\n    comp_swapchain CreateSwapChainForComposition=0x%08lx buffers=2 size=%ux%u flip=FLIP_SEQUENTIAL",
          (unsigned long)hsc, PCAPS_W, PCAPS_H);

   HANDLE hlegacy = NULL, hnt = NULL;
   HRESULT hgs = E_NOINTERFACE, hcs = E_NOINTERFACE;
   if (SUCCEEDED(hsc) && sc1 != NULL) {
      ID3D11Texture2D *bb0 = NULL;
      IDXGIResource *res = NULL;
      HRESULT hbuf = sc1->lpVtbl->GetBuffer(sc1, 0, &IID_ID3D11Texture2D, (void **)&bb0);
      if (SUCCEEDED(hbuf) && bb0 != NULL) {
         hbuf = bb0->lpVtbl->QueryInterface(bb0, &IID_IDXGIResource, (void **)&res);
      }
      if (SUCCEEDED(hbuf) && res != NULL) {
         hgs = res->lpVtbl->GetSharedHandle(res, &hlegacy); /* 旧式全局句柄 */
         IDXGIResource1 *res1 = NULL;
         if (SUCCEEDED(res->lpVtbl->QueryInterface(res, &IID_IDXGIResource1, (void **)&res1)) && res1 != NULL) {
            SECURITY_ATTRIBUTES sa; /* 可继承（-share 的 share_nt 同法；这里只探能不能取，不交给别的进程） */
            memset(&sa, 0, sizeof(sa));
            sa.nLength = sizeof(sa);
            sa.bInheritHandle = TRUE;
            hcs = res1->lpVtbl->CreateSharedHandle(res1, &sa, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                                   NULL, &hnt);
            res1->lpVtbl->Release(res1);
         }
         res->lpVtbl->Release(res);
      } else if (FAILED(hbuf)) {
         hgs = hcs = hbuf; /* 缓冲 0 都取不到：两行一起记这个原因 */
      }
      if (bb0 != NULL) {
         bb0->lpVtbl->Release(bb0);
      }
   }
   if (SUCCEEDED(hsc) && sc1 != NULL) {
      printf("\n    buf0_shared   GetSharedHandle=0x%08lx handle=%s CreateSharedHandle=0x%08lx handle=%s",
             (unsigned long)hgs, hlegacy != NULL ? "non-null" : "null", (unsigned long)hcs,
             hnt != NULL ? "non-null" : "null");
   } else {
      printf("\n    buf0_shared   GetSharedHandle=n/a CreateSharedHandle=n/a (swapchain not created)");
   }
   if (hnt != NULL) {
      CloseHandle(hnt);
   }
   /* 旧式句柄没有对应的关闭 API（进程退出即回收），合成交换链在 sc1 释放时一并拆 */

   /* ② Presentation API（只记录，不判失败）。dcomp.dll 动态取，不链 dcomp.lib（导入表不出现它）；
    * 装上不卸——进程马上退出，COM 模块没有可靠的卸载保证（-dcomp 同）。 */
   HMODULE dm = LoadLibraryA("dcomp.dll");
   if (dm == NULL) {
      printf("\n    presentation  dcomp.dll=LoadLibrary failed gle=%lu CreatePresentationFactory=n/a supported=n/a "
             "indep_flip=n/a",
             (unsigned long)GetLastError());
   } else {
      typedef HRESULT(WINAPI *PFN_PCAPS_CREATEFACTORY)(IUnknown *, REFIID, void **);
      PFN_PCAPS_CREATEFACTORY cpf =
         (PFN_PCAPS_CREATEFACTORY)(void *)(uintptr_t)GetProcAddress(dm, "CreatePresentationFactory");
      if (cpf == NULL) {
         printf("\n    presentation  dcomp.dll=loaded CreatePresentationFactory=not exported gle=%lu supported=n/a "
                "indep_flip=n/a",
                (unsigned long)GetLastError());
      } else {
         IPresentationFactory *pf = NULL;
         const HRESULT hpf = cpf((IUnknown *)dev, &PCAPS_IID_IPresentationFactory, (void **)&pf);
         if (FAILED(hpf) || pf == NULL) {
            printf("\n    presentation  dcomp.dll=loaded CreatePresentationFactory=0x%08lx supported=n/a "
                   "indep_flip=n/a",
                   (unsigned long)hpf);
         } else {
            const boolean sup = pf->lpVtbl->IsPresentationSupported(pf);
            const boolean indep = pf->lpVtbl->IsPresentationSupportedWithIndependentFlip(pf);
            printf("\n    presentation  dcomp.dll=loaded CreatePresentationFactory=0x%08lx supported=%u indep_flip=%u",
                   (unsigned long)hpf, (unsigned)sup, (unsigned)indep);
            pf->lpVtbl->Release(pf);
         }
      }
   }

   pcaps_flip_caps(ad); /* qai_dflip / qai_iflip / hwcomp 三行，仅记录 */

   /* ③ 1920x1080 两张 DEFAULT 纹理的 CopyResource 计时 + 读回比对（唯一判失败的一段）。绑定 RT|SRV 是
    * dwm 共享后备缓冲的用法，也是本驱动 GPU 拷贝条件覆盖的形状。 */
   ID3D11Texture2D *csrc = NULL, *cdst = NULL, *cstg = NULL;
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = PCAPS_W;
   td.Height = PCAPS_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
   HRESULT ht = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &csrc);
   if (SUCCEEDED(ht) && csrc != NULL) {
      ht = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &cdst);
   }
   if (SUCCEEDED(ht) && cdst != NULL) {
      D3D11_TEXTURE2D_DESC sd = td;
      sd.Usage = D3D11_USAGE_STAGING;
      sd.BindFlags = 0;
      sd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
      ht = dev->lpVtbl->CreateTexture2D(dev, &sd, NULL, &cstg);
   }
   unsigned char *pat = SUCCEEDED(ht) && cstg != NULL ? malloc((size_t)PCAPS_W * PCAPS_H * 4) : NULL;
   unsigned nok = 0;
   double sum = 0.0, mx = 0.0;
   int m = -1; /* 读回比对结果：1 = match，0 = mismatch，-1 = 读回失败 / 没运行 */
   if (pat != NULL) {
      for (unsigned y = 0; y < PCAPS_H; y++) {
         for (unsigned x = 0; x < PCAPS_W; x++) {
            offer_px(pat + ((size_t)y * PCAPS_W + x) * 4, x, y);
         }
      }
      D3D11_MAPPED_SUBRESOURCE mpr;
      memset(&mpr, 0, sizeof(mpr));
      ht = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)cstg, 0, D3D11_MAP_WRITE, 0, &mpr);
      if (SUCCEEDED(ht) && mpr.pData != NULL) {
         for (unsigned y = 0; y < PCAPS_H; y++) {
            memcpy((unsigned char *)mpr.pData + (size_t)y * mpr.RowPitch, pat + (size_t)y * PCAPS_W * 4,
                   (size_t)PCAPS_W * 4);
         }
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)cstg, 0);
         ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)csrc, (ID3D11Resource *)cstg);
         const char *how = "?";
         ht = wait_gpu_done(dev, ctx, csrc, &how) ? S_OK : E_FAIL; /* 源图样就绪（wait_gpu_done 只当同步用） */
      }
   }
   if (SUCCEEDED(ht) && csrc != NULL && cdst != NULL && pat != NULL) {
      /* 计时段把系统定时器分辨率收到 1 ms：WARP 的 EVENT 查询要等下个系统节拍才报完成（64 Hz 节拍下
       * 实测 15.5 ms，拷贝本身只 0.05 ms），Sleep(1) 的回落轮询也被量化。计完就还原。 */
      timeBeginPeriod(1);
      for (unsigned i = 0; i < PCAPS_COPIES; i++) {
         HRESULT hrq = S_OK;
         const double ms = pcaps_copy_once(dev, ctx, cdst, csrc, &hrq);
         if (ms < 0.0) {
            if (hrq == S_FALSE) { /* 5 s 作为最后的处理超时：查询一直 S_FALSE，打 timeout 而非看不出含义的 hr=0x00000001 */
               printf("\n    copy1080p     iter %u failed timeout (copy + event query, 5 s cap)", i + 1);
            } else {
               printf("\n    copy1080p     iter %u failed hr=0x%08lx (copy + event query)", i + 1,
                      (unsigned long)hrq);
            }
         } else {
            sum += ms;
            if (ms > mx) {
               mx = ms;
            }
            nok++;
         }
      }
      if (nok == PCAPS_COPIES) {
         offer_kit k; /* 复用 offer 的读回比对：整张 snap + 逐像素 offer_px（mismatch 打首个坏像素） */
         memset(&k, 0, sizeof(k));
         k.dev = dev;
         k.ctx = ctx;
         m = offer_compare(&k, cdst, "copy1080p");
      }
      timeEndPeriod(1); /* 与上面的 timeBeginPeriod(1) 成对，计时段结束还原 */
   }
   if (nok == PCAPS_COPIES) {
      printf("\n    copy1080p     n=%u/%u avg=%.3f ms max=%.3f ms readback=%s", nok, PCAPS_COPIES,
             sum / PCAPS_COPIES, mx, m == 1 ? "match" : m == 0 ? "mismatch" : "readback-failed");
   } else {
      printf("\n    copy1080p     n=%u/%u avg=n/a max=n/a readback=skipped", nok, PCAPS_COPIES);
   }

   const int ran = csrc != NULL && cdst != NULL && cstg != NULL && pat != NULL && SUCCEEDED(ht) && nok == PCAPS_COPIES;
   if (ran) {
      step_ok();
   } else {
      step_fail("presentcaps copy infrastructure incomplete (textures / pattern / copies)");
   }
   count(ran, "presentcaps_ran");
   if (ran) {
      count(m == 1, "copy_readback");
   } else {
      printf("TEST copy_readback   not run (copy section incomplete)\n");
   }

   free(pat);
   FL_REL(cstg);
   FL_REL(cdst);
   FL_REL(csrc);
   FL_REL(sc1);
   FL_REL(fac2);
   FL_REL(fac);
   FL_REL(ad);
   FL_REL(dxdev);
}

/* ---- -fsfront —— 独占全屏前缓冲的 CPU 读回判据 -------------------------------------------------
 * 独占全屏的 BitBlt 模型交换链（1 缓冲、DISCARD、B8G8R8A8_UNORM）：进全屏时运行时让本驱动建
 * 主表面。本板上它按共享可显示缓冲（分配私有标志 0x21）建，不是 F_SCANOUT；两类分配内核都
 * 不报 CpuVisible，CPU 映射（D3DKMTLock2）回 0xC000000D，读回若还按 CPU 拷贝走就什么也拷不到
 * （目的面保持原样）。后备缓冲清成一个静止的深灰后仅交一帧，再用
 * IDXGIOutput::GetDisplaySurfaceData 把前缓冲（就是那块主表面）读进一张 STAGING 纹理，Map 后
 * 比对中心与四角像素；之后退出全屏。
 *
 * 运行库在调驱动之前就可能回 DXGI_ERROR_INVALID_CALL：目的面只带 CPU_ACCESS_READ 时如此，本板
 * 在目的面带读写权限、全屏状态为 1、目的面与输出同设备同尺寸同格式时仍然如此。因此读回按变体
 * 逐个试，每种写一行 hr：入口用 IDXGIOutput::GetDisplaySurfaceData 与
 * IDXGIOutput1::GetDisplaySurfaceData1 两种，目的面用 STAGING 与 DEFAULT 两种，格式用输出当前
 * 模式的格式（GetDisplayModeList 取）与 B8G8R8A8_UNORM 两种，另有一条改用交换链的包含输出、
 * 一条 FLIP_DISCARD 交换链进全屏再读。前缓冲的变体全都到不了驱动时，判据改用本板能到达驱动的
 * 一条：交换链的可显示缓冲（0x21，CPU 映射不了）CopyResource 进 STAGING，走驱动的 gpu_readback。
 * 运行库拒绝的条件见 docs/d3d-umd/resources/resources-upload/design.md 的 D3D-RES-UPLD-MAP（映射与去映射）一节。
 * 画面仅有一帧静止纯色，窗口类背景刷与清屏色同色（26,26,31），从窗口出现到退出全屏不变色、
 * 不闪烁（P0 防闪烁规则，见 docs/testing/display-safety.md）。判据打一行 TEST fs_front PASS|FAIL。 */

#define FSFRONT_R 0.10f   /* 静止底色 0.10,0.10,0.12，显示值约 26,26,31（与窗口背景刷同色） */
#define FSFRONT_G 0.10f
#define FSFRONT_B 0.12f
#define FSFRONT_TOL 4u    /* 读回比较的每通道容差 /255 */

/* -fsfront 的读回变体个数：前缓冲的六种读法（不含 FLIP_DISCARD 与可显示缓冲两条）。 */
#define FSFRONT_VARIANTS 6

/* -fsfront 的目的面仅有这几种格式；其余格式按数值另写，不为此引入整张 DXGI 格式表。 */
static const char *
fsfront_format_name(DXGI_FORMAT f)
{
   switch (f) {
   case DXGI_FORMAT_B8G8R8A8_UNORM: return "B8G8R8A8_UNORM";
   case DXGI_FORMAT_R8G8B8A8_UNORM: return "R8G8B8A8_UNORM";
   case DXGI_FORMAT_R10G10B10A2_UNORM: return "R10G10B10A2_UNORM";
   case DXGI_FORMAT_R16G16B16A16_FLOAT: return "R16G16B16A16_FLOAT";
   default: return "other";
   }
}

/* -fsfront 的配置读数写成一行，失败时接在 FAIL 原因后面。 */
static void
fsfront_config_text(char *buf, size_t len, int fs_state, const char *out_name,
                    const char *cont_name, int out_same, const LUID *dev_luid,
                    const LUID *out_luid, int luid_same, const D3D11_TEXTURE2D_DESC *d)
{
   snprintf(buf, len,
            "fullscreen=%d output chosen=\"%s\" containing=\"%s\" same=%d; "
            "luid device=0x%08x:0x%08x output=0x%08x:0x%08x same=%d; "
            "dst %ux%u %s usage=%u cpu=0x%x bind=0x%x samples=%u",
            fs_state, out_name, cont_name, out_same,
            (unsigned)dev_luid->HighPart, (unsigned)dev_luid->LowPart,
            (unsigned)out_luid->HighPart, (unsigned)out_luid->LowPart, luid_same,
            d->Width, d->Height, fsfront_format_name(d->Format), (unsigned)d->Usage,
            d->CPUAccessFlags, d->BindFlags, d->SampleDesc.Count);
}

/* -fsfront 的一个读回变体。每种都写一行 fsfront variant 行：名字、hr、目的面描述与五点结果。 */
typedef struct fsfront_variant
{
   const char *name;    /* 变体名，写进日志与 TEST 行 */
   DXGI_FORMAT fmt;     /* 目的面格式 */
   int api1;            /* 0：IDXGIOutput::GetDisplaySurfaceData；1：IDXGIOutput1::GetDisplaySurfaceData1 */
   D3D11_USAGE usage;   /* 目的面用途 */
   UINT cpu;            /* 目的面 CPU 权限 */
   int containing;      /* 1：改用交换链的包含输出（另一个 IDXGIOutput 对象） */
   HRESULT hr;          /* 读回入口的返回值；没调到入口时为前一步的 hr */
   unsigned bad;        /* 五点里与清屏色不符的个数；没读到像素时为 5 */
   unsigned center;     /* 中心像素的 0xRRGGBB */
   int ok;              /* 调用成功且五点全对 */
} fsfront_variant;

/* -fsfront 的目的面描述：按变体的参数填一份，建面与失败原因共用。 */
static void
fsfront_fill_desc(D3D11_TEXTURE2D_DESC *d, DXGI_FORMAT fmt, uint32_t w, uint32_t h,
                  D3D11_USAGE usage, UINT cpu)
{
   memset(d, 0, sizeof(*d));
   d->Width = w;
   d->Height = h;
   d->MipLevels = 1;
   d->ArraySize = 1;
   d->Format = fmt;
   d->SampleDesc.Count = 1;
   d->Usage = usage;
   d->CPUAccessFlags = cpu;
}

/* -fsfront 的目的面：按变体建一张纹理。失败时返回 hr，*tex 为 NULL。 */
static HRESULT
fsfront_create_dst(ID3D11Device *dev, DXGI_FORMAT fmt, uint32_t w, uint32_t h,
                   D3D11_USAGE usage, UINT cpu, ID3D11Texture2D **tex)
{
   D3D11_TEXTURE2D_DESC td;

   fsfront_fill_desc(&td, fmt, w, h, usage, cpu);
   *tex = NULL;
   return dev->lpVtbl->CreateTexture2D(dev, &td, NULL, tex);
}

/* 把一张 STAGING 纹理的中心与四角与清屏色比对。返回不符的个数（映射失败时为 5），
 * 中心像素写进 *center。 */
static unsigned
fsfront_points(ID3D11Texture2D *tex, uint32_t w, uint32_t h, unsigned want, unsigned *center)
{
   static const char *const names[5] = { "top-left", "top-right", "bottom-left", "bottom-right", "center" };
   unsigned xs[5], ys[5];
   unsigned bad = 0u;
   IDXGISurface *surf = NULL;
   DXGI_MAPPED_RECT mr;
   HRESULT hr;

   *center = 0u;
   xs[0] = 0u;     ys[0] = 0u;
   xs[1] = w - 1u; ys[1] = 0u;
   xs[2] = 0u;     ys[2] = h - 1u;
   xs[3] = w - 1u; ys[3] = h - 1u;
   xs[4] = w / 2u; ys[4] = h / 2u;

   hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGISurface, (void **)&surf);
   if (FAILED(hr) || surf == NULL) {
      printf("\n    fsfront points: QueryInterface(IID_IDXGISurface) failed, hr=0x%08lx", (unsigned long)hr);
      return 5u;
   }
   memset(&mr, 0, sizeof(mr));
   hr = surf->lpVtbl->Map(surf, &mr, DXGI_MAP_READ);
   if (FAILED(hr) || mr.pBits == NULL) {
      printf("\n    fsfront points: IDXGISurface::Map(READ) failed, hr=0x%08lx", (unsigned long)hr);
      FL_REL(surf);
      return 5u;
   }
   for (unsigned i = 0; i < 5; i++) {
      /* B8G8R8A8：内存里依次是 B、G、R、A */
      const BYTE *p = (const BYTE *)mr.pBits + (size_t)ys[i] * (size_t)mr.Pitch + (size_t)xs[i] * 4u;
      const unsigned b = p[0], g = p[1], r = p[2];
      const unsigned px = (r << 16) | (g << 8) | b;
      if (i == 4u) {
         *center = px;
      }
      if ((unsigned)abs((int)r - (int)((want >> 16) & 0xFFu)) > FSFRONT_TOL ||
          (unsigned)abs((int)g - (int)((want >> 8) & 0xFFu)) > FSFRONT_TOL ||
          (unsigned)abs((int)b - (int)(want & 0xFFu)) > FSFRONT_TOL) {
         if (bad == 0u) {
            printf("\n    fsfront %s (%u,%u) got %u,%u,%u want %u,%u,%u", names[i], xs[i], ys[i], r, g, b,
                   (want >> 16) & 0xFFu, (want >> 8) & 0xFFu, want & 0xFFu);
         }
         bad++;
      }
   }
   surf->lpVtbl->Unmap(surf);
   FL_REL(surf);
   return bad;
}

/* 调读回入口把前缓冲读进 dst。返回入口的 hr；接口取不到时返回那一步的 hr。 */
static HRESULT
fsfront_call_read(IDXGIOutput *out, ID3D11Texture2D *dst, int api1)
{
   IDXGIResource *res = NULL;
   IDXGISurface *surf = NULL;
   IDXGIOutput1 *out1 = NULL;
   HRESULT hr;

   if (api1) {
      hr = out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput1, (void **)&out1);
      if (SUCCEEDED(hr) && out1 != NULL) {
         hr = dst->lpVtbl->QueryInterface(dst, &IID_IDXGIResource, (void **)&res);
      }
      if (SUCCEEDED(hr) && res != NULL) {
         hr = out1->lpVtbl->GetDisplaySurfaceData1(out1, res);
      }
   } else {
      hr = dst->lpVtbl->QueryInterface(dst, &IID_IDXGISurface, (void **)&surf);
      if (SUCCEEDED(hr) && surf != NULL) {
         hr = out->lpVtbl->GetDisplaySurfaceData(out, surf);
      }
   }
   FL_REL(res);
   FL_REL(surf);
   FL_REL(out1);
   return hr;
}

/* 运行一个读回变体：建目的面、调读回入口、（目的面不是 STAGING 时）拷到 STAGING、比对五点。
 * 每种变体写一行，字段与 TEST 行一致，按这些行判断运行库在哪一项上拒绝。 */
static void
fsfront_run_variant(ID3D11Device *dev, ID3D11DeviceContext *ctx, IDXGIOutput *out,
                    IDXGIOutput *containing, fsfront_variant *v, uint32_t w, uint32_t h, unsigned want)
{
   ID3D11Texture2D *dst = NULL, *copy = NULL, *read = NULL;
   IDXGIOutput *use = v->containing ? containing : out;
   HRESULT hr;
   unsigned bad = 5u, center = 0u;

   v->hr = E_FAIL;
   v->bad = 5u;
   v->center = 0u;
   v->ok = 0;
   if (use == NULL) {
      printf("\n    fsfront variant %s: no output to read from", v->name);
      goto out;
   }
   hr = fsfront_create_dst(dev, v->fmt, w, h, v->usage, v->cpu, &dst);
   if (FAILED(hr) || dst == NULL) {
      v->hr = hr;
      printf("\n    fsfront variant %s: CreateTexture2D failed, hr=0x%08lx", v->name, (unsigned long)hr);
      goto out;
   }
   v->hr = fsfront_call_read(use, dst, v->api1);
   if (SUCCEEDED(v->hr)) {
      if (v->usage == D3D11_USAGE_STAGING) {
         read = dst;
      } else {
         hr = fsfront_create_dst(dev, v->fmt, w, h, D3D11_USAGE_STAGING,
                                 D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE, &copy);
         if (SUCCEEDED(hr) && copy != NULL) {
            ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)copy, (ID3D11Resource *)dst);
            read = copy;
         } else {
            printf("\n    fsfront variant %s: staging copy destination failed, hr=0x%08lx", v->name,
                   (unsigned long)hr);
         }
      }
      if (read != NULL) {
         /* 仅有 B8G8R8A8_UNORM 的目的面能按字节比对；其余格式的变体仅记 hr */
         if (v->fmt == DXGI_FORMAT_B8G8R8A8_UNORM) {
            bad = fsfront_points(read, w, h, want, &center);
         }
      }
   }
   v->bad = bad;
   v->center = center;
   v->ok = (read != NULL && v->fmt == DXGI_FORMAT_B8G8R8A8_UNORM && bad == 0u) ? 1 : 0;
   {
      char pts[16];
      if (v->fmt == DXGI_FORMAT_B8G8R8A8_UNORM) {
         snprintf(pts, sizeof pts, "%u/5", 5u - bad);
      } else {
         snprintf(pts, sizeof pts, "n/a");
      }
      printf("\n    fsfront variant %s: hr=0x%08lx dst %ux%u %s usage=%u cpu=0x%x points=%s center=0x%06x",
             v->name, (unsigned long)v->hr, w, h, fsfront_format_name(v->fmt), (unsigned)v->usage, v->cpu,
             pts, center);
   }
out:
   FL_REL(copy);
   FL_REL(dst);
}

/* 输出当前模式的格式与刷新率：按桌面矩形在 GetDisplayModeList 的结果里找同尺寸的模式，取刷新率
 * 最高的一个。找不到时回 B8G8R8A8_UNORM。 */
static DXGI_FORMAT
fsfront_current_mode_format(IDXGIOutput *out, uint32_t w, uint32_t h, unsigned *num, unsigned *den)
{
   static const DXGI_FORMAT candidates[] = {
      DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
      DXGI_FORMAT_R10G10B10A2_UNORM, DXGI_FORMAT_R16G16B16A16_FLOAT,
   };
   DXGI_FORMAT best_fmt = DXGI_FORMAT_B8G8R8A8_UNORM;
   unsigned best_num = 0u, best_den = 1u;
   int found = 0;

   *num = 0u;
   *den = 1u;
   for (unsigned c = 0; c < sizeof(candidates) / sizeof(candidates[0]); c++) {
      UINT n = 0u;
      DXGI_MODE_DESC *modes;
      if (FAILED(out->lpVtbl->GetDisplayModeList(out, candidates[c], 0, &n, NULL)) || n == 0u) {
         continue;
      }
      modes = (DXGI_MODE_DESC *)calloc(n, sizeof(*modes));
      if (modes == NULL) {
         continue;
      }
      if (FAILED(out->lpVtbl->GetDisplayModeList(out, candidates[c], 0, &n, modes))) {
         free(modes);
         continue;
      }
      for (UINT i = 0; i < n; i++) {
         if (modes[i].Width != w || modes[i].Height != h) {
            continue;
         }
         if (!found ||
             (unsigned long long)modes[i].RefreshRate.Numerator * best_den >
             (unsigned long long)best_num * modes[i].RefreshRate.Denominator) {
            best_fmt = candidates[c];
            best_num = modes[i].RefreshRate.Numerator;
            best_den = modes[i].RefreshRate.Denominator;
            found = 1;
         }
      }
      free(modes);
   }
   *num = best_num;
   *den = best_den;
   return best_fmt;
}

/* 本板能到达驱动的读回：交换链的可显示缓冲（分配私有标志 0x21，CPU 映射不了）拷进 STAGING。
 * 它不走运行库的 GetDisplaySurfaceData，用来验证"源是 CPU 映射不了的可显示资源、目的是
 * STAGING"的读回路径（驱动的 gpu_readback）。必须在 Present 之前做：DISCARD 交换链交帧之后
 * 后备缓冲的内容未定义。返回五点里不符的个数（建面或映射失败时为 5）。 */
static unsigned
fsfront_backbuffer_readback(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *bb,
                            uint32_t w, uint32_t h, unsigned want, unsigned *center)
{
   ID3D11Texture2D *stg = NULL;
   unsigned bad = 5u;
   HRESULT hr;

   *center = 0u;
   hr = fsfront_create_dst(dev, DXGI_FORMAT_B8G8R8A8_UNORM, w, h, D3D11_USAGE_STAGING,
                           D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE, &stg);
   if (FAILED(hr) || stg == NULL) {
      printf("\n    fsfront displayable-buffer readback: CreateTexture2D failed, hr=0x%08lx",
             (unsigned long)hr);
      return 5u;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)bb);
   bad = fsfront_points(stg, w, h, want, center);
   FL_REL(stg);
   return bad;
}

/* FLIP_DISCARD 交换链进全屏再读一次。开发板实测这条窗口链的 SetFullscreenState(TRUE) 成功：
 * -fsfront 的输出是 fullscreen=1、hr=0x887a0001，其中 fullscreen 只在进全屏成功之后才写 1，
 * 同一行的 hr 是之后读前缓冲的返回值，不是进全屏的结果。这里记下建交换链与进全屏的 hr；
 * 进得去才读回。 */
static void
fsfront_flip_variant(ID3D11Device *dev, ID3D11DeviceContext *ctx, IDXGIFactory *fac, HWND hwnd,
                     IDXGIOutput *out, uint32_t w, uint32_t h, unsigned want, fsfront_variant *v)
{
   IDXGISwapChain *sc = NULL;
   ID3D11Texture2D *bb = NULL, *dst = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   DXGI_SWAP_CHAIN_DESC sd;
   HRESULT hr;
   int fullscreen = 0;
   unsigned bad = 5u, center = 0u;

   v->hr = E_FAIL;
   v->bad = 5u;
   v->center = 0u;
   v->ok = 0;
   memset(&sd, 0, sizeof(sd));
   sd.BufferDesc.Width = w;
   sd.BufferDesc.Height = h;
   sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   sd.SampleDesc.Count = 1;
   sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
   sd.BufferCount = 2;   /* flip 模型至少两缓冲 */
   sd.OutputWindow = hwnd;
   sd.Windowed = TRUE;
   sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
   hr = fac->lpVtbl->CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc);
   if (FAILED(hr) || sc == NULL) {
      v->hr = hr;
      printf("\n    fsfront variant %s: CreateSwapChain failed, hr=0x%08lx", v->name, (unsigned long)hr);
      goto out;
   }
   hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
   if (SUCCEEDED(hr) && bb != NULL) {
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &rtv);
   }
   if (SUCCEEDED(hr) && rtv != NULL) {
      const float clear[4] = { FSFRONT_R, FSFRONT_G, FSFRONT_B, 1.0f };
      /* 先交一帧窗口化再进全屏：flip 模型在进全屏这一步就可能被拒 */
      ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, clear);
      sc->lpVtbl->Present(sc, 1, 0);
      hr = sc->lpVtbl->SetFullscreenState(sc, TRUE, out);
      if (SUCCEEDED(hr)) {
         fullscreen = 1;
         win_pump();
         ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, clear);
         sc->lpVtbl->Present(sc, 1, 0);
         Sleep(100);
         hr = fsfront_create_dst(dev, DXGI_FORMAT_B8G8R8A8_UNORM, w, h, D3D11_USAGE_STAGING,
                                 D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE, &dst);
         if (SUCCEEDED(hr) && dst != NULL) {
            hr = fsfront_call_read(out, dst, 0);
            if (SUCCEEDED(hr)) {
               bad = fsfront_points(dst, w, h, want, &center);
            }
         }
      }
   }
   v->hr = hr;
   v->bad = bad;
   v->center = center;
   v->ok = (bad == 0u) ? 1 : 0;
   printf("\n    fsfront variant %s: hr=0x%08lx fullscreen=%d dst %ux%u B8G8R8A8_UNORM usage=%u "
          "cpu=0x%x points=%u/5 center=0x%06x",
          v->name, (unsigned long)v->hr, fullscreen, w, h, (unsigned)D3D11_USAGE_STAGING,
          (unsigned)(D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE), 5u - bad, center);
out:
   if (fullscreen && sc != NULL) {
      sc->lpVtbl->SetFullscreenState(sc, FALSE, NULL);
   }
   FL_REL(dst);
   FL_REL(rtv);
   FL_REL(bb);
   FL_REL(sc);
}

static void
run_fsfront(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   HWND hwnd = NULL;
   IDXGISwapChain *sc = NULL;
   ID3D11Texture2D *bb = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   IDXGIOutput *out = NULL;
   IDXGIOutput *cont_out = NULL;   /* 交换链的包含输出，留到读回变体用完再放 */
   HBRUSH brush = NULL;
   uint32_t w = 0u, h = 0u;
   LONG mx = 0, my = 0;
   int fullscreen = 0;
   int ok = 0;
   unsigned bad = 0u;      /* 与清屏色不符的取样点个数 */
   unsigned center = 0u;   /* 中心像素的 0xRRGGBB，失败时打进 TEST 行 */
   const char *used = "none";   /* 判据采用的那条读回路径，写进 TEST 行 */
   int backbuffer_ok = 0;  /* 可显示缓冲读回的五点是否全对 */
   unsigned backbuffer_center = 0u;
   DXGI_FORMAT mode_fmt = DXGI_FORMAT_B8G8R8A8_UNORM;   /* 输出当前模式的格式 */
   unsigned mode_num = 0u, mode_den = 1u;               /* 输出当前模式的刷新率 */
   const unsigned want = ((unsigned)(FSFRONT_R * 255.0f + 0.5f) << 16) |
                         ((unsigned)(FSFRONT_G * 255.0f + 0.5f) << 8) |
                         (unsigned)(FSFRONT_B * 255.0f + 0.5f);
   char detail[1024];
   HRESULT hr = S_OK;
   const char *what = "";
   /* 读回前的配置读数：全屏状态、包含输出、两边的适配器 LUID 与目的面描述。
    * 失败时整组写进 FAIL 原因，下一次上板不用再猜运行库在哪一项上拒绝。 */
   int fs_state = 0;
   int out_same = 0;
   int luid_same = 0;
   char out_name[96] = "?";
   char cont_name[96] = "?";
   LUID dev_luid;
   LUID out_luid;
   D3D11_TEXTURE2D_DESC dst_desc;
   memset(&dev_luid, 0, sizeof dev_luid);
   memset(&out_luid, 0, sizeof out_luid);
   memset(&dst_desc, 0, sizeof dst_desc);

   snprintf(detail, sizeof detail, "not run");

   /* 建窗口之前设 DPI 感知：缩放不是 100% 时 GetMonitorInfo 给逻辑尺寸，交换链就不是显示器
    * 物理像素，全屏主表面会与桌面分辨率不一致 */
   {
      DWORD gle = 0;
      const int lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 2) {
         printf("    fsfront dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)\n");
      } else if (lvl == 1) {
         printf("    fsfront dpi system aware (SetProcessDPIAware fallback)\n");
      } else {
         printf("    fsfront dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }

   step_begin("fsfront: primary monitor borderless window");
   {
      MONITORINFO mi;
      memset(&mi, 0, sizeof(mi));
      mi.cbSize = sizeof(mi);
      HMONITOR mon = MonitorFromWindow(NULL, MONITOR_DEFAULTTOPRIMARY);
      if (mon != NULL && GetMonitorInfoA(mon, &mi)) {
         mx = mi.rcMonitor.left;
         my = mi.rcMonitor.top;
         w = (uint32_t)(mi.rcMonitor.right - mi.rcMonitor.left);
         h = (uint32_t)(mi.rcMonitor.bottom - mi.rcMonitor.top);
      } else {
         mx = 0;
         my = 0;
         w = (uint32_t)GetSystemMetrics(SM_CXSCREEN);
         h = (uint32_t)GetSystemMetrics(SM_CYSCREEN);
      }
   }
   if (w == 0u || h == 0u) {
      snprintf(detail, sizeof detail, "primary monitor reports an empty rectangle");
      step_fail(detail);
      goto out;
   }
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      /* 窗口类背景刷与清屏色同色：窗口出现到第一帧之间不出现白底，退出全屏时也不闪 */
      brush = CreateSolidBrush(RGB(26, 26, 31));
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = brush;
      wc.lpszClassName = "d3d11probe-fsfront";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-fsfront", "d3d11probe -fsfront", WS_POPUP, mx, my,
                             (int)w, (int)h, NULL, NULL, hi, NULL);
      if (hwnd == NULL) {
         snprintf(detail, sizeof detail, "CreateWindowEx failed, gle=%lu", (unsigned long)GetLastError());
         step_fail(detail);
         goto out;
      }
      dc_no_round_corners(hwnd);
      win_show_dark(hwnd);
      win_pump();
      step_ok();
   }

   step_begin("fsfront: blt-model swapchain");
   what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (SUCCEEDED(hr) && fac != NULL) {
      DXGI_SWAP_CHAIN_DESC sd;
      memset(&sd, 0, sizeof(sd));
      sd.BufferDesc.Width = w;
      sd.BufferDesc.Height = h;
      sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      sd.SampleDesc.Count = 1;
      sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      sd.BufferCount = 1;   /* 顺序 / 丢弃模型的 1 缓冲：运行时另建一块主表面当前缓冲 */
      sd.OutputWindow = hwnd;
      sd.Windowed = TRUE;   /* 先建窗口化，随后 SetFullscreenState 进独占全屏 */
      sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
      what = "CreateSwapChain (DISCARD, 1 buffer)";
      hr = fac->lpVtbl->CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc);
   }
   if (SUCCEEDED(hr) && sc != NULL) {
      what = "GetBuffer(0)";
      hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
   }
   if (SUCCEEDED(hr) && bb != NULL) {
      what = "CreateRenderTargetView (back buffer)";
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &rtv);
   }
   if (FAILED(hr) || sc == NULL || rtv == NULL) {
      snprintf(detail, sizeof detail, "%s failed, hr=0x%08lx", what, (unsigned long)hr);
      step_fail(detail);
      goto out;
   }
   printf("\n    fsfront swapchain %ux%u buffers=1 format=B8G8R8A8_UNORM sample=1 effect=DISCARD windowed=1",
          w, h);
   printf("\n    fsfront picture  one still frame, color=0.10,0.10,0.12 (%u,%u,%u); nothing moves, no flash\n",
          (want >> 16) & 0xFFu, (want >> 8) & 0xFFu, want & 0xFFu);
   step_ok();

   /* 进独占全屏：运行时在这一步让本驱动建主表面（分配带 F_SCANOUT 或共享可显示标志 0x21）。失败就判 FAIL 并写 hr——
    * 没有独占全屏就没有要读回的前缓冲。进全屏要求本窗口在前台、并给出要占用的输出，所以先提到
    * 前台再按主输出切换（枚举不到输出时传 NULL，由运行时按窗口所在的输出处理）。 */
   step_begin("fsfront: SetFullscreenState(TRUE)");
   SetForegroundWindow(hwnd);
   BringWindowToTop(hwnd);
   SetWindowPos(hwnd, HWND_TOPMOST, mx, my, (int)w, (int)h, SWP_SHOWWINDOW);
   win_pump();
   if (out == NULL && ad != NULL) {
      ad->lpVtbl->EnumOutputs(ad, 0, &out); /* 取不到就传 NULL */
   }
   what = "SetFullscreenState(TRUE, primary output)";
   hr = sc->lpVtbl->SetFullscreenState(sc, TRUE, out);
   if (FAILED(hr)) {
      snprintf(detail, sizeof detail, "%s failed, hr=0x%08lx (exclusive fullscreen unavailable)", what,
               (unsigned long)hr);
      step_fail(detail);
      goto out;
   }
   fullscreen = 1;
   win_pump();
   step_ok();

   /* 读回前的配置读数。运行库只在这个输出处于独占全屏、目的面带 CPU 写权限时
    * 才把读回交给驱动；把这几项写出来，失败时一并进 FAIL 原因。
    * 包含输出留到读回变体用完再放：其中一条变体就改用这个对象读。 */
   {
      BOOL fs = FALSE;
      IDXGIOutput *fs_out = NULL;
      IDXGIAdapter *o_ad = NULL;
      DXGI_OUTPUT_DESC od, cd;
      DXGI_ADAPTER_DESC dad, oad;
      HRESULT hfs, hcont;

      memset(&od, 0, sizeof od);
      memset(&cd, 0, sizeof cd);
      memset(&dad, 0, sizeof dad);
      memset(&oad, 0, sizeof oad);
      hfs = sc->lpVtbl->GetFullscreenState(sc, &fs, &fs_out);
      fs_state = (SUCCEEDED(hfs) && fs) ? 1 : 0;
      if (out != NULL) {
         out->lpVtbl->GetDesc(out, &od);
         wdesc_to_utf8(od.DeviceName, out_name, sizeof out_name);
      }
      hcont = sc->lpVtbl->GetContainingOutput(sc, &cont_out);
      if (SUCCEEDED(hcont) && cont_out != NULL) {
         cont_out->lpVtbl->GetDesc(cont_out, &cd);
         wdesc_to_utf8(cd.DeviceName, cont_name, sizeof cont_name);
         out_same = (out != NULL && wcscmp(od.DeviceName, cd.DeviceName) == 0) ? 1 : 0;
      }
      if (ad != NULL && SUCCEEDED(ad->lpVtbl->GetDesc(ad, &dad))) {
         dev_luid = dad.AdapterLuid;
      }
      if (out != NULL &&
          SUCCEEDED(out->lpVtbl->GetParent(out, &IID_IDXGIAdapter, (void **)&o_ad)) &&
          o_ad != NULL && SUCCEEDED(o_ad->lpVtbl->GetDesc(o_ad, &oad))) {
         out_luid = oad.AdapterLuid;
         luid_same = (dev_luid.HighPart == out_luid.HighPart &&
                      dev_luid.LowPart == out_luid.LowPart) ? 1 : 0;
      }
      printf("\n    fsfront fullscreen state=%d hr=0x%08lx target=%p chosen=%p containing=%p same=%d",
             fs_state, (unsigned long)hfs, (void *)fs_out, (void *)out, (void *)cont_out,
             (void *)fs_out == (void *)out ? 1 : 0);
      printf("\n    fsfront output chosen=\"%s\" containing=\"%s\" same=%d hr=0x%08lx",
             out_name, cont_name, out_same, (unsigned long)hcont);
      printf("\n    fsfront adapter device=0x%08x:0x%08x output=0x%08x:0x%08x same=%d",
             (unsigned)dev_luid.HighPart, (unsigned)dev_luid.LowPart,
             (unsigned)out_luid.HighPart, (unsigned)out_luid.LowPart, luid_same);
      FL_REL(o_ad);
      FL_REL(fs_out);
   }

   /* 输出当前模式的格式：目的面按它建一份，与 B8G8R8A8_UNORM 各试一次 */
   if (out != NULL) {
      mode_fmt = fsfront_current_mode_format(out, w, h, &mode_num, &mode_den);
      printf("\n    fsfront current mode %ux%u %s %u/%u (from GetDisplayModeList)", w, h,
             fsfront_format_name(mode_fmt), mode_num, mode_den);
   }

   /* 一帧：清屏 + Present(1,0)。整段仅有这一帧，画面不变 */
   step_begin("fsfront: clear and one Present");
   {
      const float clear[4] = { FSFRONT_R, FSFRONT_G, FSFRONT_B, 1.0f };
      ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, clear);
      /* 可显示缓冲的读回放在 Present 之前：DISCARD 交换链交帧之后后备缓冲的内容未定义 */
      bad = fsfront_backbuffer_readback(dev, ctx, bb, w, h, want, &backbuffer_center);
      backbuffer_ok = (bad == 0u) ? 1 : 0;
      printf("\n    fsfront displayable-buffer readback (0x21 source -> staging): points=%u/5 center=0x%06x",
             5u - bad, backbuffer_center);
      what = "Present(1,0)";
      hr = sc->lpVtbl->Present(sc, 1, 0);
      win_pump();
      if (FAILED(hr)) {
         snprintf(detail, sizeof detail, "%s failed, hr=0x%08lx", what, (unsigned long)hr);
         step_fail(detail);
         goto out;
      }
      Sleep(100); /* 让这次 Present 落到前缓冲，再读它 */
      step_ok();
   }

   /* 保持段（-hold H）：仍在独占全屏，每 100 ms 清成同一底色再交一帧，画面不变、不闪。
    * 截屏判据在这一段里截：桌面复制只在画面有更新时出帧，所以要持续交帧；后面的读回变体会退出全屏、
    * 换一条 FLIP_DISCARD 交换链再进全屏，这类过渡期间桌面复制按文档返回 DXGI_ERROR_ACCESS_LOST，
    * 屏幕 DC 也可能取到过渡中的画面，都不是稳定的全屏画面。这一步的标题是截屏脚本等待的就绪行，
    * 标题固定不变（step_begin 只存指针），秒数另起一行写。 */
   if (g_mpo_hold > 0u) {
      const float clear[4] = { FSFRONT_R, FSFRONT_G, FSFRONT_B, 1.0f };
      const double hold_ms = (double)g_mpo_hold * 1000.0;
      const double t0 = now_ms();
      unsigned presents = 0u;
      unsigned failed = 0u;
      HRESULT first_bad = S_OK;

      step_begin("fsfront: hold in fullscreen");
      while (now_ms() - t0 < hold_ms) {
         HRESULT hp;

         /* DISCARD 交换链交帧之后后备缓冲内容未定义，每帧先清 */
         ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, clear);
         hp = sc->lpVtbl->Present(sc, 1, 0);
         presents++;
         if (FAILED(hp)) {
            if (failed == 0u) {
               first_bad = hp;
            }
            failed++;
         }
         win_pump();
         Sleep(100);
      }
      printf("\n    fsfront hold %u s: presents=%u failed=%u first_failure_hr=0x%08lx", g_mpo_hold, presents, failed,
             (unsigned long)first_bad);
      step_ok();
   }

   /* 读前缓冲的变体：运行库在调驱动之前就可能拒绝，每种变体写一行 hr，下一次上板按这些行定案 */
   step_begin("fsfront: front-buffer readback variants");
   {
      fsfront_variant vars[FSFRONT_VARIANTS];
      int best = -1;

      memset(vars, 0, sizeof vars);
      /* FAIL 原因里写主变体（STAGING、B8G8R8A8_UNORM）的目的面描述 */
      fsfront_fill_desc(&dst_desc, DXGI_FORMAT_B8G8R8A8_UNORM, w, h, D3D11_USAGE_STAGING,
                        D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE);
      /* 目的面 STAGING、B8G8R8A8_UNORM、旧入口：上一版的读法 */
      vars[0].name = "gdsd-staging-bgra";
      vars[0].fmt = DXGI_FORMAT_B8G8R8A8_UNORM;
      vars[0].usage = D3D11_USAGE_STAGING;
      vars[0].cpu = D3D11_CPU_ACCESS_READ | D3D11_CPU_ACCESS_WRITE;
      /* 目的面 STAGING、输出当前模式的格式 */
      vars[1] = vars[0];
      vars[1].name = "gdsd-staging-mode";
      vars[1].fmt = mode_fmt;
      /* IDXGIOutput1::GetDisplaySurfaceData1、目的面 STAGING */
      vars[2] = vars[0];
      vars[2].name = "gdsd1-staging-bgra";
      vars[2].api1 = 1;
      /* IDXGIOutput1::GetDisplaySurfaceData1、目的面 DEFAULT，读回后拷到 STAGING */
      vars[3] = vars[2];
      vars[3].name = "gdsd1-default-bgra";
      vars[3].usage = D3D11_USAGE_DEFAULT;
      vars[3].cpu = 0;
      /* 与前一项相同，格式换成输出当前模式的格式 */
      vars[4] = vars[3];
      vars[4].name = "gdsd1-default-mode";
      vars[4].fmt = mode_fmt;
      /* 旧入口，但改用交换链的包含输出（另一个 IDXGIOutput 对象） */
      vars[5] = vars[0];
      vars[5].name = "gdsd-containing-bgra";
      vars[5].containing = 1;

      for (unsigned i = 0; i < FSFRONT_VARIANTS; i++) {
         fsfront_run_variant(dev, ctx, out, cont_out, &vars[i], w, h, want);
      }
      for (unsigned i = 0; i < FSFRONT_VARIANTS; i++) {
         if (vars[i].ok) {
            best = (int)i;
            break;
         }
      }
      if (best >= 0) {
         used = vars[best].name;
         center = vars[best].center;
         ok = 1;
         printf("\n    fsfront front-buffer readback reached the driver: variant %s center=0x%06x",
                used, center);
      } else {
         /* 全都到不了驱动：把每种变体的 hr 写进 FAIL 原因，下一次上板按这些值定案 */
         size_t at = 0u;
         for (unsigned i = 0; i < FSFRONT_VARIANTS; i++) {
            const int n = snprintf(detail + at, sizeof detail - at, "%s%s hr=0x%08lx",
                                   i == 0u ? "" : ", ", vars[i].name, (unsigned long)vars[i].hr);
            if (n <= 0 || (size_t)n >= sizeof detail - at) {
               break;
            }
            at += (size_t)n;
         }
         printf("\n    fsfront no front-buffer variant reached the driver: %s", detail);
      }
      step_ok();
   }

   /* 前缓冲读不到时用可显示缓冲的读回判：源是 CPU 映射不了的可显示资源、目的是 STAGING，
    * 走驱动的 gpu_readback，这是本板能到达驱动的读回路径 */
   if (!ok) {
      if (backbuffer_ok) {
         used = "displayable-buffer-staging";
         center = backbuffer_center;
         ok = 1;
      } else {
         char cfg[384];
         fsfront_config_text(cfg, sizeof cfg, fs_state, out_name, cont_name, out_same,
                             &dev_luid, &out_luid, luid_same, &dst_desc);
         snprintf(detail + strlen(detail), sizeof detail - strlen(detail),
                  "; no readback path matched the clear color 0x%06x (displayable buffer center 0x%06x); %s",
                  want, backbuffer_center, cfg);
      }
   }

   /* FLIP_DISCARD 交换链进全屏再读一次：开发板实测这条窗口链进得去全屏（见上一条注释的取值），
    * 这里记下 hr。先退出全屏：同一窗口同时只能有一个交换链占着独占全屏。 */
   step_begin("fsfront: FLIP_DISCARD swapchain fullscreen readback");
   {
      fsfront_variant flip;

      if (fullscreen && sc != NULL) {
         const HRESULT hf = sc->lpVtbl->SetFullscreenState(sc, FALSE, NULL);
         if (FAILED(hf)) {
            printf("\n    fsfront SetFullscreenState(FALSE) before the flip variant failed, hr=0x%08lx",
                   (unsigned long)hf);
         }
         fullscreen = 0;
      }
      memset(&flip, 0, sizeof flip);
      flip.name = "flip-discard-fullscreen";
      fsfront_flip_variant(dev, ctx, fac, hwnd, out, w, h, want, &flip);
      if (flip.ok && !ok) {
         used = flip.name;
         center = flip.center;
         ok = 1;
      }
      step_ok();
   }

out:
   /* 退出全屏：无论成败都退（失败时也要把显示模式还给桌面） */
   if (fullscreen && sc != NULL) {
      const HRESULT hf = sc->lpVtbl->SetFullscreenState(sc, FALSE, NULL);
      if (FAILED(hf)) {
         printf("\n    fsfront SetFullscreenState(FALSE) failed, hr=0x%08lx\n", (unsigned long)hf);
      }
      fullscreen = 0;
   }
   FL_REL(cont_out);
   FL_REL(out);
   FL_REL(rtv);
   FL_REL(bb);
   if (sc != NULL) {
      /* 规范要求先退全屏再释放交换链；上面的退出失败时也正常释放 */
      sc->lpVtbl->Release(sc);
      sc = NULL;
   }
   FL_REL(fac);
   FL_REL(ad);
   FL_REL(dxdev);
   if (brush != NULL) {
      DeleteObject(brush);
   }
   if (hwnd != NULL) {
      /* 窗口至少留 1 秒再撤（与其它模式同口径），避免一闪而过 */
      Sleep(300);
      DestroyWindow(hwnd);
      win_pump();
   }

   if (ok) {
      ++g_pass;
      printf("TEST fs_front   PASS %ux%u readback=%s center=0x%06x corners=4/4\n", w, h, used, center);
   } else {
      ++g_fail;
      printf("TEST fs_front   FAIL %s\n", detail);
   }
}

/* 呈现方式的计数：按 IDXGISwapChainMedia::GetFrameStatisticsMedia 的 CompositionMode 归类，只记录、不进判据。
 * -dflip 每帧采一次，-mpo、-mpoyuv、-dswap 每秒采一次 */
typedef struct {
   unsigned composed, overlay, none, failure, na;
   int reason_printed;
} mpo_modes;

/* 一次 CompositionMode 采样。media 取不到或调用失败都记 n/a；失败原因只打第一次。tag 是行首的模块名
 * （-dflip 用 "dflip"，-mpo / -mpoyuv 用 "mpo"，-dswap 用 "dswap"） */
static void
mpo_sample_mode(const char *tag, IDXGISwapChainMedia *media, mpo_modes *m)
{
   DXGI_FRAME_STATISTICS_MEDIA st;
   if (media == NULL) {
      m->na++;
      return;
   }
   memset(&st, 0, sizeof(st));
   const HRESULT hr = media->lpVtbl->GetFrameStatisticsMedia(media, &st);
   if (FAILED(hr)) {
      m->na++;
      if (!m->reason_printed) {
         m->reason_printed = 1;
         printf("\n    %s media GetFrameStatisticsMedia failed, hr=0x%08lx; counting n/a\n", tag, (unsigned long)hr);
      }
      return;
   }
   switch (st.CompositionMode) {
   case DXGI_FRAME_PRESENTATION_MODE_COMPOSED:
      m->composed++;
      break;
   case DXGI_FRAME_PRESENTATION_MODE_OVERLAY:
      m->overlay++;
      break;
   case DXGI_FRAME_PRESENTATION_MODE_NONE:
      m->none++;
      break;
   case DXGI_FRAME_PRESENTATION_MODE_COMPOSITION_FAILURE:
      m->failure++;
      break;
   default: /* 枚举以外的值（驱动给了未定义值）也记 n/a，不猜 */
      m->na++;
      break;
   }
}

/* ---- -dflip：直接翻转的屏上探针 ----------------------------------------------------------------------------------
 * 盖住主显示器的无边框窗口 + 翻页模型交换链（3 缓冲、B8G8R8A8_UNORM、FLIP_DISCARD），三段各约 2 秒：段 1 仅有
 * 应用窗口；段 2 在正中盖一个 320x200 的深灰无边框小窗；段 3 撤掉小窗。画面是固定深灰底 + 一个 48x48 青绿方块
 * 按时间平移，每帧仅挪方块。禁止写为整屏换色或频闪画面（光敏性癫痫，P0 安全规则，见 docs/testing/display-safety.md）。
 * 建窗前设 per-monitor DPI 感知，窗口与交换链按主显示器的物理像素。判据：交换链建成、小窗建成、三段各至少
 * 1 帧、Present 无失败、正常退出。类型 19/28 的查询仅记录、不判。 */

#define DFLIP_SEG_MS 2000u       /* 每段时长：只保证 >= 1 秒，三段合计约 6 秒 */
#define DFLIP_BLOCK_MAX 48u      /* 方块边长上限（防闪烁规则上限 64） */
#define DFLIP_SPEED_PX_S 220.0   /* 方块水平平移速度（像素/秒），约 8.5 s 走完 1920 宽后折返 */
#define DFLIP_POPUP_W 320u       /* 段 2 的小窗尺寸 */
#define DFLIP_POPUP_H 200u
#define DFLIP_BG_R 0.10f         /* 固定底色 0.10,0.10,0.12，显示值约 26,26,31 */
#define DFLIP_BG_G 0.10f
#define DFLIP_BG_B 0.12f
#define DFLIP_BLOCK_R 0.00f      /* 方块固定青绿 0.00,0.80,0.70，显示值约 0,204,179 */
#define DFLIP_BLOCK_G 0.80f
#define DFLIP_BLOCK_B 0.70f

/* 方块左上角的 x：按开运行以来的时间在 [0, 宽 - 边长] 里往返。按时间而不按帧算，帧率变化时移动速度不变 */
static uint32_t
dflip_block_x(uint32_t range, double ms)
{
   if (range == 0u) {
      return 0u;
   }
   const double span = 2.0 * (double)range;
   const double p = fmod(DFLIP_SPEED_PX_S * ms / 1000.0, span);
   return (uint32_t)(p <= (double)range ? p : span - p);
}

/* 一段的帧循环：每帧整窗清成固定底色 + 把方块纹理拷到 (x, y) + Present(1,0) + Sleep 16 ms。
 * 段长按时间算，至少 1 帧；每次 Present 之后采一次呈现方式（只记录）。返回最后一次 Present 的 HRESULT。 */
static HRESULT
dflip_segment(IDXGISwapChain *sc, IDXGISwapChainMedia *media, ID3D11DeviceContext *ctx, ID3D11Resource *bb,
              ID3D11RenderTargetView *bb_rtv, ID3D11Resource *block, uint32_t w, uint32_t h, uint32_t bs,
              double t_base_ms, double seg_ms, uint32_t *frames, mpo_modes *modes)
{
   const float bg[4] = { DFLIP_BG_R, DFLIP_BG_G, DFLIP_BG_B, 1.0f };
   const uint32_t range = w > bs ? w - bs : 0u;
   const int y = (int)((h - bs) / 2u); /* 竖直方向固定在中间 */
   LARGE_INTEGER t0;
   HRESULT hr = S_OK;
   uint32_t n = 0;

   QueryPerformanceCounter(&t0);
   for (;;) {
      LARGE_INTEGER now;
      QueryPerformanceCounter(&now);
      const double el = (double)(now.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
      const int x = (int)dflip_block_x(range, t_base_ms + el);
      ctx->lpVtbl->ClearRenderTargetView(ctx, bb_rtv, bg);
      ctx->lpVtbl->CopySubresourceRegion(ctx, bb, 0, (UINT)x, (UINT)y, 0, block, 0, NULL);
      hr = sc->lpVtbl->Present(sc, 1, 0);
      n++;
      if (SUCCEEDED(hr)) {
         mpo_sample_mode("dflip", media, modes);
      }
      win_pump();
      Sleep(16);
      if (FAILED(hr) || (el >= seg_ms && n >= 1u)) {
         break;
      }
   }
   *frames = n;
   return hr;
}

/* 一段的判据：Present 失败时把段号与 HRESULT 写进失败信息；失败即早停，帧循环不再等满 2 秒 */
static void
dflip_segment_result(int seg, HRESULT hr)
{
   if (SUCCEEDED(hr)) {
      step_ok();
   } else {
      char msg[96];
      snprintf(msg, sizeof(msg), "segment %d Present failed, hr=0x%08lx (early stop)", seg, (unsigned long)hr);
      step_fail(msg);
   }
}

/* 一段的呈现方式计数，单独成行，在该段的步骤行之后打。截屏判读用它看截屏期间应用的帧是合成、叠加还是
 * 两者都不是（none，SDK 的说法是既非合成也非叠加）；other 是接口取不到、调用失败或枚举以外的取值。
 * 只记录、不进判据 */
static void
dflip_print_modes(int seg, const mpo_modes *m)
{
   printf("    dflip seg%d mode composed=%u overlay=%u none=%u failure=%u other=%u\n", seg, m->composed, m->overlay,
          m->none, m->failure, m->na);
}

/* -dflip：盖住主显示器的无边框窗口（出现时就是深灰）+ 翻页模型交换链 + 三段画面。
 * 中途的小窗也从出现那一刻起就是深灰（同一深灰背景刷 + win_show_dark 的 cloak）。 */
static void
run_dflip(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   HWND hwnd = NULL, pop = NULL;
   IDXGISwapChain *sc = NULL;
   IDXGISwapChainMedia *media = NULL;
   mpo_modes modes[3];
   ID3D11Texture2D *bb = NULL, *block = NULL;
   ID3D11RenderTargetView *bb_rtv = NULL, *block_rtv = NULL;
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   HBRUSH brush = NULL;
   HRESULT seg_hr[3] = { S_OK, S_OK, S_OK };
   uint32_t nseg[3] = { 0u, 0u, 0u };
   uint32_t w = 0u, h = 0u, bs = DFLIP_BLOCK_MAX;
   LONG mx = 0, my = 0;
   int frames_ok = 0;
   int swap_ok = 0;
   HRESULT hr = S_OK;
   const char *what = "";

   memset(modes, 0, sizeof(modes));

   /* 建窗口之前设 DPI 感知：否则缩放不是 100% 时 GetMonitorInfo 给逻辑尺寸，DWM 再把窗口放大，
    * 交换链就不是显示器物理像素，段 1/3 不会真正 1:1 直接翻转。 */
   {
      DWORD gle = 0;
      const int lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 2) {
         printf("    dflip dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)\n");
      } else if (lvl == 1) {
         printf("    dflip dpi system aware (SetProcessDPIAware fallback)\n");
      } else {
         printf("    dflip dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }

   step_begin("dflip: primary monitor borderless window");

   /* 主显示器矩形。WS_POPUP 没有边框，客户区就等于显示器矩形（板上 1920x1080）。
    * 上面设过 per-monitor DPI 感知，这里拿到的是物理像素。 */
   {
      MONITORINFO mi;
      memset(&mi, 0, sizeof(mi));
      mi.cbSize = sizeof(mi);
      HMONITOR mon = MonitorFromWindow(NULL, MONITOR_DEFAULTTOPRIMARY);
      if (mon != NULL && GetMonitorInfoA(mon, &mi)) {
         mx = mi.rcMonitor.left;
         my = mi.rcMonitor.top;
         w = (uint32_t)(mi.rcMonitor.right - mi.rcMonitor.left);
         h = (uint32_t)(mi.rcMonitor.bottom - mi.rcMonitor.top);
      } else {
         mx = 0;
         my = 0;
         w = (uint32_t)GetSystemMetrics(SM_CXSCREEN);
         h = (uint32_t)GetSystemMetrics(SM_CYSCREEN);
      }
   }
   if (w == 0u || h == 0u) {
      step_fail("primary monitor reports an empty rectangle");
      goto out;
   }
   if (bs > w) {
      bs = w;
   }
   if (bs > h) {
      bs = h;
   }

   /* 窗口类背景刷与首帧底色同色（深灰 26,26,31），窗口出现到第一帧之间不出现白底 */
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      brush = CreateSolidBrush(RGB(26, 26, 31));
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = brush;
      wc.lpszClassName = "d3d11probe-dflip";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      wc.lpszClassName = "d3d11probe-dflip-popup";
      RegisterClassExA(&wc);
      hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-dflip", "d3d11probe -dflip", WS_POPUP, mx, my, (int)w, (int)h,
                             NULL, NULL, hi, NULL);
      if (hwnd == NULL) {
         step_fail("CreateWindowEx failed");
         printf("    gle=%lu\n", (unsigned long)GetLastError());
         goto out;
      }
      dc_no_round_corners(hwnd); /* Windows 11 不切圆角，四角不留桌面 */
      step_ok();
   }

   /* 设备 → 适配器 → 工厂（-presentcaps 同款）；类型 19/28 与硬件合成标志复用 pcaps_flip_caps，只记录 */
   step_begin("dflip: adapter caps and factory");
   what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   printf("\n    dflip window  borderless primary monitor %ux%u at (%ld,%ld)", w, h, (long)mx, (long)my);
   pcaps_flip_caps(ad); /* 只记录；WARP 上查不到时打 n/a，不判失败 */
   if (FAILED(hr) || fac == NULL) {
      step_fail("device adapter / factory unavailable");
      goto out;
   }
   step_ok();

   /* 翻页模型交换链：3 缓冲、B8G8R8A8_UNORM、单采样、窗口化，尺寸等于客户区（= 显示器矩形） */
   step_begin("dflip: flip-model swapchain");
   {
      DXGI_SWAP_CHAIN_DESC sd;
      memset(&sd, 0, sizeof(sd));
      sd.BufferDesc.Width = w;
      sd.BufferDesc.Height = h;
      sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      sd.SampleDesc.Count = 1;
      sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      sd.BufferCount = 3;
      sd.OutputWindow = hwnd;
      sd.Windowed = TRUE;
      sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
      what = "CreateSwapChain (FLIP_DISCARD, 3 buffers)";
      hr = fac->lpVtbl->CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc);
   }
   if (SUCCEEDED(hr) && sc != NULL) {
      what = "GetBuffer(0)";
      hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
   }
   if (SUCCEEDED(hr) && bb != NULL) {
      what = "CreateRenderTargetView (back buffer)";
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &bb_rtv);
   }
   if (SUCCEEDED(hr)) {
      D3D11_TEXTURE2D_DESC td;
      const float bc[4] = { DFLIP_BLOCK_R, DFLIP_BLOCK_G, DFLIP_BLOCK_B, 1.0f };
      memset(&td, 0, sizeof(td));
      td.Width = bs;
      td.Height = bs;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (block)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &block);
      if (SUCCEEDED(hr) && block != NULL) {
         what = "CreateRenderTargetView (block)";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)block, NULL, &block_rtv);
      }
      if (SUCCEEDED(hr) && block_rtv != NULL) {
         ctx->lpVtbl->ClearRenderTargetView(ctx, block_rtv, bc); /* 方块整块同一颜色，只清一次 */
      }
   }
   if (FAILED(hr) || sc == NULL || bb_rtv == NULL || block_rtv == NULL) {
      step_fail("swapchain / back buffer / block texture setup failed");
      goto out;
   }
   swap_ok = 1;
   printf("\n    dflip swapchain %ux%u buffers=3 format=B8G8R8A8_UNORM sample=1 flip=FLIP_DISCARD windowed=1", w, h);
   printf("\n    dflip picture  background=0.10,0.10,0.12 block=%ux%u color=0.00,0.80,0.70 speed=%.0f px/s", bs, bs,
          DFLIP_SPEED_PX_S);
   /* 呈现方式的采样接口：取不到时每帧记一次 other，只记录、不进判据 */
   {
      const HRESULT mhr = sc->lpVtbl->QueryInterface(sc, &IID_IDXGISwapChainMedia, (void **)&media);
      if (FAILED(mhr)) {
         media = NULL;
         printf("\n    dflip media IDXGISwapChainMedia unavailable, hr=0x%08lx; CompositionMode counting other",
                (unsigned long)mhr);
      }
   }
   printf("\n");
   step_ok();

   /* 窗口出现时就是深灰（类背景刷 + cloak + DwmFlush），从这一刻起算显示时间 */
   win_show_dark(hwnd);
   win_pump();

   /* 第 1 段的时长可由 -seconds 加长：截屏脚本要在这一段里建好截屏会话再截若干秒，缺省的 2 秒在开发板上不够。
    * 第 2、3 段不变；方块的位置按三段连续的时间算。 */
   const double seg1_ms = g_dflip_seconds ? (double)g_dflip_seconds * 1000.0 : (double)DFLIP_SEG_MS;

   step_begin("dflip: seg1 app window only");
   seg_hr[0] = dflip_segment(sc, media, ctx, (ID3D11Resource *)bb, bb_rtv, (ID3D11Resource *)block, w, h, bs, 0.0,
                             seg1_ms, &nseg[0], &modes[0]);
   dflip_segment_result(1, seg_hr[0]);
   dflip_print_modes(1, &modes[0]);

   step_begin("dflip: seg2 320x200 popup over the app window");
   {
      const LONG pw = (LONG)(w > DFLIP_POPUP_W ? DFLIP_POPUP_W : w);
      const LONG ph = (LONG)(h > DFLIP_POPUP_H ? DFLIP_POPUP_H : h);
      pop = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-dflip-popup", "d3d11probe -dflip popup", WS_POPUP,
                            mx + (LONG)(w - (uint32_t)pw) / 2, my + (LONG)(h - (uint32_t)ph) / 2, (int)pw, (int)ph,
                            NULL, NULL, GetModuleHandleA(NULL), NULL);
      if (pop != NULL) {
         dc_no_round_corners(pop);
         win_show_dark(pop); /* 小窗出现时也是深灰，不从白底出现 */
         SetWindowPos(pop, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
         win_pump();
      } else {
         /* 盖小窗再撤掉是本测试的核心之一：建不出小窗就没有段 2，判失败并写原因 */
         const DWORD gle = GetLastError();
         const HRESULT phr = HRESULT_FROM_WIN32(gle != ERROR_SUCCESS ? gle : ERROR_GEN_FAILURE);
         char msg[128];
         snprintf(msg, sizeof(msg), "popup CreateWindowEx failed, gle=%lu hr=0x%08lx", (unsigned long)gle,
                  (unsigned long)phr);
         step_fail(msg);
         seg_hr[1] = phr;
      }
   }
   if (pop != NULL) {
      seg_hr[1] = dflip_segment(sc, media, ctx, (ID3D11Resource *)bb, bb_rtv, (ID3D11Resource *)block, w, h, bs,
                                seg1_ms, (double)DFLIP_SEG_MS, &nseg[1], &modes[1]);
      dflip_segment_result(2, seg_hr[1]);
      dflip_print_modes(2, &modes[1]);
      /* 段 2 结束后、段 3 开始前隐藏并销毁小窗：小窗不退回自己没画过的白底 */
      ShowWindow(pop, SW_HIDE);
      win_pump();
      DestroyWindow(pop);
      win_pump();
      pop = NULL;
   }

   step_begin("dflip: seg3 popup removed");
   seg_hr[2] = dflip_segment(sc, media, ctx, (ID3D11Resource *)bb, bb_rtv, (ID3D11Resource *)block, w, h, bs,
                             seg1_ms + (double)DFLIP_SEG_MS, (double)DFLIP_SEG_MS, &nseg[2], &modes[2]);
   dflip_segment_result(3, seg_hr[2]);
   dflip_print_modes(3, &modes[2]);

   frames_ok = swap_ok && SUCCEEDED(seg_hr[0]) && SUCCEEDED(seg_hr[1]) && SUCCEEDED(seg_hr[2]) && nseg[0] >= 1u &&
               nseg[1] >= 1u && nseg[2] >= 1u;

out:
   printf("\n    dflip seg1 frames=%u seg2=%u seg3=%u\n", nseg[0], nseg[1], nseg[2]);
   if (!swap_ok && what[0] != '\0') {
      printf("    %s failed, hr=0x%08lx\n", what, (unsigned long)hr);
   }
   if (hwnd != NULL) {
      win_retire(hwnd); /* 至少显示 1 秒，先隐藏再释放交换链：窗口不退回白底 */
   }
   if (block_rtv != NULL) {
      block_rtv->lpVtbl->Release(block_rtv);
   }
   if (block != NULL) {
      block->lpVtbl->Release(block);
   }
   if (bb_rtv != NULL) {
      bb_rtv->lpVtbl->Release(bb_rtv);
   }
   if (bb != NULL) {
      bb->lpVtbl->Release(bb);
   }
   if (media != NULL) {
      media->lpVtbl->Release(media);
   }
   if (sc != NULL) {
      sc->lpVtbl->Release(sc);
   }
   if (fac != NULL) {
      fac->lpVtbl->Release(fac);
   }
   if (ad != NULL) {
      ad->lpVtbl->Release(ad);
   }
   if (dxdev != NULL) {
      dxdev->lpVtbl->Release(dxdev);
   }
   if (hwnd != NULL) {
      DestroyWindow(hwnd);
      win_pump();
   }
   if (brush != NULL) {
      DeleteObject(brush); /* 窗口都已销毁；类留到进程退出 */
   }
   count(frames_ok, "dflip");
}

/* ---- -hwfq：硬件翻转队列的排队探针 ------------------------------------------------------------------------
 * 盖住主显示器的无边框窗口 + 翻页模型交换链（6 缓冲、B8G8R8A8_UNORM、FLIP_DISCARD、最大帧延迟 6）。
 * 窗口盖满屏幕时 dwm 可以把应用交换链提升为独立翻转，系统随后把带目标时刻的第 3 版翻页成批交给驱动，
 * 驱动的软件队列才有内容可排。三段：段 1 连续 Present(1,0) 约 3 秒、段 2 连续 Present(2,0) 约 3 秒，
 * 两段每帧取一次帧统计，按 PresentCount 与 SyncRefreshCount 的增量算每帧占的刷新次数；段 3 以 Present(2,0)
 * 连续交 6 帧之后立即释放交换链与窗口，队列里仍有未显示的帧，取消与清空的路径由此到达驱动。
 * 段 3 用间隔 2 不用间隔 1：系统按"上一笔开始显示的那次垂直同步 + 间隔 × 帧长 − 半帧"给目标时刻
 * （docs/display/scanout/hw-flip-queue/platform.md 的"间隔换算时刻"），间隔 1 的目标落在下一次帧开始之前，
 * 驱动按规定立即写入、不入队；开发板实测：段 1 入队 0 笔、段 2 的 96 帧入队 95 笔，间隔 1 的段 3
 * 释放时队列是空的，系统没有可取消的项，两个取消 DDI 一次也没被调。释放之前打一行 hwfq seg 3 before release：
 * 已交的帧数（GetLastPresentCount）、已显示的最后一帧（GetFrameStatistics 的 PresentCount）与两者之差。
 * 三段每交一帧另采一次 IDXGISwapChainMedia::GetFrameStatisticsMedia 的 CompositionMode，运行结束打一行
 * hwfq mode，系统的合成与叠加各占多少帧由此直接可读（只记录、不进判据）。
 * 画面与 -dflip 相同：固定深灰底 + 一个 48x48 青绿方块按时间平移，每帧仅挪方块。禁止写为整屏换色或
 * 频闪画面（光敏性癫痫，P0 安全规则，见 docs/testing/display-safety.md）。 */

#define HWFQ_SEG_MS 3000u    /* 段 1、段 2 各约 3 秒：60 Hz 下每段约 180 帧，间隔 2 时约 90 帧 */
#define HWFQ_BUFFERS 6u      /* 交换链缓冲数，同时作为最大帧延迟：驱动的每层队列深度为 8 */
#define HWFQ_TAIL_FRAMES 6u  /* 段 3 交这么多帧后立即释放交换链 */
#define HWFQ_TAIL_INTERVAL 2u /* 段 3 的 Present 间隔：间隔 1 的翻页系统给的目标已到时，驱动不入队（见上） */
#define HWFQ_MIN_FRAMES 60u  /* 每段至少这么多帧才判间隔：一段 3 秒在 24 Hz 下也够 */
#define HWFQ_SPACING_PCT 90u /* 间隔相符的帧不少于 90%：窗口提升为独立翻转之前的几帧会不符 */

/* 一段的计数。judged 是有前后两次统计、能算间隔的帧数；spacing_ok 是其中每帧占的刷新次数等于
 * Present 间隔的帧数。取统计失败的帧只计数，不进 judged。 */
typedef struct {
   uint32_t presents;    /* Present 调用次数 */
   uint32_t present_fail; /* Present 失败的次数，第一次失败即早停 */
   uint32_t stats_ok;     /* 取到帧统计的帧数 */
   uint32_t stats_bad;    /* 取统计失败的帧数，例如统计不连续 */
   uint32_t judged;       /* 有前后两次统计的帧数 */
   uint32_t spacing_ok;   /* 上面这些帧里间隔相符的帧数 */
   int prev_valid;        /* 上一帧的统计有效 */
   DXGI_FRAME_STATISTICS prev;
} hwfq_seg;

/* 取一次帧统计并与上一次比较：PresentCount 的增量是两次取样之间的 Present 次数，SyncRefreshCount 的
 * 增量是这段时间经过的垂直同步次数，两者之比就是每帧占的刷新次数（SDK `dxgi.h` 的 DXGI_FRAME_STATISTICS）。
 * 取统计失败（例如统计不连续）时不判这一帧，下一帧重新取基线。 */
static void
hwfq_sample(IDXGISwapChain *sc, uint32_t sync_interval, hwfq_seg *st)
{
   DXGI_FRAME_STATISTICS fs;
   memset(&fs, 0, sizeof(fs));
   const HRESULT hr = sc->lpVtbl->GetFrameStatistics(sc, &fs);
   if (FAILED(hr)) {
      st->stats_bad++;
      st->prev_valid = 0;
      return;
   }
   st->stats_ok++;
   if (st->prev_valid && fs.PresentCount >= st->prev.PresentCount &&
       fs.SyncRefreshCount >= st->prev.SyncRefreshCount) {
      const UINT dp = fs.PresentCount - st->prev.PresentCount;
      const UINT dr = fs.SyncRefreshCount - st->prev.SyncRefreshCount;
      if (dp >= 1u) {
         st->judged++;
         if ((uint64_t)dr == (uint64_t)sync_interval * (uint64_t)dp) {
            st->spacing_ok++;
         }
      }
   }
   st->prev = fs;
   st->prev_valid = 1;
}

/* 一段的帧循环：每帧整窗清成固定底色 + 把方块纹理拷到 (x, y) + Present + 泵消息，不 Sleep。
 * 每交成一帧采一次呈现方式（只记录，段 3 也采）；ms 非 0 时按时间停、每帧另取一次帧统计，ms 为 0 时按帧数停、
 * 不取帧统计（段 3 只关心退出）。返回最后一次 Present 的 HRESULT，Present 失败即早停。 */
static HRESULT
hwfq_segment(IDXGISwapChain *sc, IDXGISwapChainMedia *media, ID3D11DeviceContext *ctx, ID3D11Resource *bb,
             ID3D11RenderTargetView *bb_rtv, ID3D11Resource *block, uint32_t w, uint32_t h, uint32_t bs,
             double t_base_ms, uint32_t sync_interval, uint32_t ms, uint32_t frames_max, hwfq_seg *st,
             mpo_modes *modes)
{
   const float bg[4] = { DFLIP_BG_R, DFLIP_BG_G, DFLIP_BG_B, 1.0f };
   const uint32_t range = w > bs ? w - bs : 0u;
   const int y = (int)((h - bs) / 2u); /* 竖直方向固定在中间 */
   LARGE_INTEGER t0;
   HRESULT hr = S_OK;

   QueryPerformanceCounter(&t0);
   for (;;) {
      LARGE_INTEGER now;
      QueryPerformanceCounter(&now);
      const double el = (double)(now.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
      const int x = (int)dflip_block_x(range, t_base_ms + el);
      ctx->lpVtbl->ClearRenderTargetView(ctx, bb_rtv, bg);
      ctx->lpVtbl->CopySubresourceRegion(ctx, bb, 0, (UINT)x, (UINT)y, 0, block, 0, NULL);
      hr = sc->lpVtbl->Present(sc, sync_interval, 0);
      st->presents++;
      if (FAILED(hr)) {
         st->present_fail++;
         break;
      }
      /* 呈现方式每交成一帧采一次：系统这一帧是合成还是直接上叠加平面，由末尾那一行 hwfq mode 汇总 */
      mpo_sample_mode("hwfq", media, modes);
      if (ms != 0u) {
         hwfq_sample(sc, sync_interval, st);
      }
      win_pump();
      if (ms != 0u) {
         if (el >= (double)ms) {
            break;
         }
      } else if (st->presents >= frames_max) {
         break;
      }
   }
   return hr;
}

/* 一段的汇总行与判据：至少 60 帧、Present 没有失败、有统计的帧里间隔相符的不少于 90%。
 * 不通过时把各项实际值写进一行原因。 */
static int
hwfq_seg_result(const char *name, int seg, uint32_t interval, const hwfq_seg *st, HRESULT hr)
{
   printf("    hwfq seg %d interval %u: presents %u, stats %u, spacing ok %u/%u, present failures %u", seg,
          interval, st->presents, st->stats_ok, st->spacing_ok, st->judged, st->present_fail);
   if (st->stats_bad != 0u) {
      printf(", stats failures %u (not judged)", st->stats_bad);
   }
   printf("\n");
   const int ok = st->presents >= HWFQ_MIN_FRAMES && st->present_fail == 0u && st->judged != 0u &&
                  (uint64_t)st->spacing_ok * 100u >= (uint64_t)st->judged * HWFQ_SPACING_PCT && SUCCEEDED(hr);
   if (!ok) {
      printf("    hwfq seg %d interval %u FAIL: presents %u (need at least %u), spacing ok %u/%u (need %u%%), "
             "present failures %u, last hr=0x%08lx\n",
             seg, interval, st->presents, HWFQ_MIN_FRAMES, st->spacing_ok, st->judged, HWFQ_SPACING_PCT,
             st->present_fail, (unsigned long)hr);
   }
   count(ok, name);
   return ok;
}

/* 段末的步骤结果：Present 失败写段号与 HRESULT，其余仅有耗时。 */
static void
hwfq_step_result(int seg, HRESULT hr)
{
   if (SUCCEEDED(hr)) {
      step_ok();
   } else {
      char msg[96];
      snprintf(msg, sizeof(msg), "segment %d Present failed, hr=0x%08lx (early stop)", seg, (unsigned long)hr);
      step_fail(msg);
   }
}

/* 系统记下的 Present 次数（交成与排队都算），只记录。取不到时写出 HRESULT。 */
static void
hwfq_print_last(IDXGISwapChain *sc, int seg)
{
   UINT last = 0;
   const HRESULT hr = sc->lpVtbl->GetLastPresentCount(sc, &last);
   if (SUCCEEDED(hr)) {
      printf("    hwfq seg %d last present count %u\n", seg, (unsigned)last);
   } else {
      printf("    hwfq seg %d last present count n/a (hr=0x%08lx)\n", seg, (unsigned long)hr);
   }
}

/* 段 3 释放交换链之前：已交的帧数与已显示的最后一帧之差就是未显示的帧（排在系统或驱动的队列里），系统要在
 * 释放时取消或等它们显示完。只记录；取不到时写出两个 HRESULT。 */
static void
hwfq_print_pending(IDXGISwapChain *sc)
{
   UINT last = 0;
   DXGI_FRAME_STATISTICS fs;
   memset(&fs, 0, sizeof(fs));
   const HRESULT hl = sc->lpVtbl->GetLastPresentCount(sc, &last);
   const HRESULT hs = sc->lpVtbl->GetFrameStatistics(sc, &fs);
   if (SUCCEEDED(hl) && SUCCEEDED(hs) && fs.PresentCount <= last) {
      printf("    hwfq seg 3 before release: last present count %u, last shown present count %u, %u frame(s) "
             "presented and not yet shown\n",
             (unsigned)last, (unsigned)fs.PresentCount, (unsigned)(last - fs.PresentCount));
   } else {
      printf("    hwfq seg 3 before release: last present count %u (hr=0x%08lx), last shown present count %u "
             "(GetFrameStatistics hr=0x%08lx), frames not yet shown unknown\n",
             (unsigned)last, (unsigned long)hl, (unsigned)fs.PresentCount, (unsigned long)hs);
   }
}

/* -hwfq：盖住主显示器的无边框窗口（出现时就是深灰）+ 6 缓冲的翻页模型交换链 + 三段。 */
static void
run_hwfq(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   HWND hwnd = NULL;
   IDXGISwapChain *sc = NULL;
   IDXGISwapChainMedia *media = NULL;
   ID3D11Texture2D *bb = NULL, *block = NULL;
   ID3D11RenderTargetView *bb_rtv = NULL, *block_rtv = NULL;
   IDXGIDevice *dxdev = NULL;
   IDXGIDevice1 *dxdev1 = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   HBRUSH brush = NULL;
   hwfq_seg segs[3];
   mpo_modes modes;
   HRESULT seg_hr[3] = { S_OK, S_OK, S_OK };
   uint32_t w = 0u, h = 0u, bs = DFLIP_BLOCK_MAX;
   LONG mx = 0, my = 0;
   int swap_ok = 0;
   HRESULT hr = S_OK;
   const char *what = "";

   memset(segs, 0, sizeof(segs));
   memset(&modes, 0, sizeof(modes));

   /* 建窗口之前设 DPI 感知：窗口与交换链按主显示器的物理像素，否则缩放不是 100% 时交换链被 DWM 放大，
    * 不会真正按屏幕尺寸直接翻转 */
   {
      DWORD gle = 0;
      const int lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 2) {
         printf("    hwfq dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)\n");
      } else if (lvl == 1) {
         printf("    hwfq dpi system aware (SetProcessDPIAware fallback)\n");
      } else {
         printf("    hwfq dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }

   step_begin("hwfq: primary monitor borderless window");

   {
      MONITORINFO mi;
      memset(&mi, 0, sizeof(mi));
      mi.cbSize = sizeof(mi);
      HMONITOR mon = MonitorFromWindow(NULL, MONITOR_DEFAULTTOPRIMARY);
      if (mon != NULL && GetMonitorInfoA(mon, &mi)) {
         mx = mi.rcMonitor.left;
         my = mi.rcMonitor.top;
         w = (uint32_t)(mi.rcMonitor.right - mi.rcMonitor.left);
         h = (uint32_t)(mi.rcMonitor.bottom - mi.rcMonitor.top);
      } else {
         mx = 0;
         my = 0;
         w = (uint32_t)GetSystemMetrics(SM_CXSCREEN);
         h = (uint32_t)GetSystemMetrics(SM_CYSCREEN);
      }
   }
   if (w == 0u || h == 0u) {
      step_fail("primary monitor reports an empty rectangle");
      goto out;
   }
   if (bs > w) {
      bs = w;
   }
   if (bs > h) {
      bs = h;
   }

   /* 窗口类背景刷与首帧底色同色（深灰 26,26,31），窗口出现到第一帧之间不出现白底 */
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      brush = CreateSolidBrush(RGB(26, 26, 31));
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = brush;
      wc.lpszClassName = "d3d11probe-hwfq";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-hwfq", "d3d11probe -hwfq", WS_POPUP, mx, my, (int)w, (int)h,
                             NULL, NULL, hi, NULL);
      if (hwnd == NULL) {
         step_fail("CreateWindowEx failed");
         printf("    gle=%lu\n", (unsigned long)GetLastError());
         goto out;
      }
      dc_no_round_corners(hwnd); /* Windows 11 不切圆角，四角不留桌面 */
      step_ok();
   }

   /* 设备 → 适配器 → 工厂；类型 19/28 与硬件合成标志复用 -presentcaps 的写法，只记录 */
   step_begin("hwfq: adapter caps and factory");
   what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   printf("\n    hwfq window  borderless primary monitor %ux%u at (%ld,%ld)", w, h, (long)mx, (long)my);
   pcaps_flip_caps(ad); /* 只记录；WARP 上查不到时打 n/a，不判失败 */
   if (FAILED(hr) || fac == NULL) {
      step_fail("device adapter / factory unavailable");
      goto out;
   }
   step_ok();

   /* 翻页模型交换链：6 缓冲、B8G8R8A8_UNORM、单采样、窗口化，尺寸等于客户区（= 显示器矩形）。
    * 最大帧延迟也取 6：Present 在队列满时才阻塞，连续提交的帧留在驱动与系统里等待显示。 */
   step_begin("hwfq: flip-model swapchain, 6 buffers, frame latency 6");
   what = "QueryInterface(IDXGIDevice1)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice1, (void **)&dxdev1);
   if (SUCCEEDED(hr) && dxdev1 != NULL) {
      what = "IDXGIDevice1::SetMaximumFrameLatency";
      hr = dxdev1->lpVtbl->SetMaximumFrameLatency(dxdev1, HWFQ_BUFFERS);
      if (FAILED(hr)) {
         printf("\n    hwfq SetMaximumFrameLatency(%u) hr=0x%08lx\n", HWFQ_BUFFERS, (unsigned long)hr);
      }
   }
   if (SUCCEEDED(hr)) {
      DXGI_SWAP_CHAIN_DESC sd;
      memset(&sd, 0, sizeof(sd));
      sd.BufferDesc.Width = w;
      sd.BufferDesc.Height = h;
      sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      sd.SampleDesc.Count = 1;
      sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      sd.BufferCount = HWFQ_BUFFERS;
      sd.OutputWindow = hwnd;
      sd.Windowed = TRUE;
      sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
      what = "CreateSwapChain (FLIP_DISCARD, 6 buffers)";
      hr = fac->lpVtbl->CreateSwapChain(fac, (IUnknown *)dev, &sd, &sc);
   }
   if (SUCCEEDED(hr) && sc != NULL) {
      what = "GetBuffer(0)";
      hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
   }
   if (SUCCEEDED(hr) && bb != NULL) {
      what = "CreateRenderTargetView (back buffer)";
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &bb_rtv);
   }
   if (SUCCEEDED(hr)) {
      D3D11_TEXTURE2D_DESC td;
      const float bc[4] = { DFLIP_BLOCK_R, DFLIP_BLOCK_G, DFLIP_BLOCK_B, 1.0f };
      memset(&td, 0, sizeof(td));
      td.Width = bs;
      td.Height = bs;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (block)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &block);
      if (SUCCEEDED(hr) && block != NULL) {
         what = "CreateRenderTargetView (block)";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)block, NULL, &block_rtv);
      }
      if (SUCCEEDED(hr) && block_rtv != NULL) {
         ctx->lpVtbl->ClearRenderTargetView(ctx, block_rtv, bc); /* 方块整块同一颜色，只清一次 */
      }
   }
   if (FAILED(hr) || sc == NULL || bb_rtv == NULL || block_rtv == NULL) {
      step_fail("swapchain / back buffer / block texture setup failed");
      goto out;
   }
   swap_ok = 1;
   /* 呈现方式的采样接口：取不到不判失败，每帧采样都记 n/a 并打一次原因 */
   {
      const HRESULT mhr = sc->lpVtbl->QueryInterface(sc, &IID_IDXGISwapChainMedia, (void **)&media);
      if (FAILED(mhr)) {
         media = NULL;
         printf("\n    hwfq media IDXGISwapChainMedia unavailable, hr=0x%08lx; CompositionMode counting n/a",
                (unsigned long)mhr);
      }
   }
   printf("\n    hwfq swapchain %ux%u buffers=%u format=B8G8R8A8_UNORM sample=1 flip=FLIP_DISCARD windowed=1 "
          "max frame latency %u",
          w, h, HWFQ_BUFFERS, HWFQ_BUFFERS);
   printf("\n    hwfq picture  background=0.10,0.10,0.12 block=%ux%u color=0.00,0.80,0.70 speed=%.0f px/s\n", bs, bs,
          DFLIP_SPEED_PX_S);
   step_ok();

   win_show_dark(hwnd);
   win_pump();

   step_begin("hwfq: seg1 Present(1,0) about 3 s");
   seg_hr[0] = hwfq_segment(sc, media, ctx, (ID3D11Resource *)bb, bb_rtv, (ID3D11Resource *)block, w, h, bs, 0.0,
                            1u, HWFQ_SEG_MS, 0u, &segs[0], &modes);
   hwfq_step_result(1, seg_hr[0]);
   hwfq_print_last(sc, 1);
   hwfq_seg_result("hwfq_seg1", 1, 1u, &segs[0], seg_hr[0]);

   step_begin("hwfq: seg2 Present(2,0) about 3 s");
   seg_hr[1] = hwfq_segment(sc, media, ctx, (ID3D11Resource *)bb, bb_rtv, (ID3D11Resource *)block, w, h, bs,
                            (double)HWFQ_SEG_MS, 2u, HWFQ_SEG_MS, 0u, &segs[1], &modes);
   hwfq_step_result(2, seg_hr[1]);
   hwfq_print_last(sc, 2);
   hwfq_seg_result("hwfq_seg2", 2, 2u, &segs[1], seg_hr[1]);

   /* 段 3：以间隔 2 交 6 帧之后立即释放交换链，队列里的帧远多于系统已经显示的一帧，取消与清空由此到达驱动。
    * 窗口类背景刷是深灰，释放期间窗口也不出现白底；随后隐藏并销毁。 */
   step_begin("hwfq: seg3 six frames at interval 2 then swapchain and window teardown");
   seg_hr[2] = hwfq_segment(sc, media, ctx, (ID3D11Resource *)bb, bb_rtv, (ID3D11Resource *)block, w, h, bs,
                            2.0 * (double)HWFQ_SEG_MS, HWFQ_TAIL_INTERVAL, 0u, HWFQ_TAIL_FRAMES, &segs[2], &modes);
   {
      const int tail_ok = SUCCEEDED(seg_hr[2]) && segs[2].presents == HWFQ_TAIL_FRAMES && segs[2].present_fail == 0u;
      printf("    hwfq seg 3 interval %u: presents %u, present failures %u\n", HWFQ_TAIL_INTERVAL, segs[2].presents,
             segs[2].present_fail);
      hwfq_print_pending(sc);
      if (!tail_ok) {
         printf("\n    hwfq seg 3 FAIL: presents %u (need %u), present failures %u, last hr=0x%08lx\n",
                segs[2].presents, HWFQ_TAIL_FRAMES, segs[2].present_fail, (unsigned long)seg_hr[2]);
      }
      /* 先放掉视图与后备缓冲的引用，再释放交换链：队列里的帧在 Release 里被取消 */
      if (block_rtv != NULL) {
         block_rtv->lpVtbl->Release(block_rtv);
         block_rtv = NULL;
      }
      if (block != NULL) {
         block->lpVtbl->Release(block);
         block = NULL;
      }
      if (bb_rtv != NULL) {
         bb_rtv->lpVtbl->Release(bb_rtv);
         bb_rtv = NULL;
      }
      if (bb != NULL) {
         bb->lpVtbl->Release(bb);
         bb = NULL;
      }
      /* 呈现方式接口也持有交换链的一份引用：先放掉它，下面释放交换链时才真正销毁交换链，
       * 队列里未显示的帧才在这一次释放里被取消（段 3 的取消路径靠这一点） */
      if (media != NULL) {
         media->lpVtbl->Release(media);
         media = NULL;
      }
      if (sc != NULL) {
         sc->lpVtbl->Release(sc);
         sc = NULL;
      }
      if (hwnd != NULL) {
         win_retire(hwnd);
         DestroyWindow(hwnd);
         win_pump();
         hwnd = NULL;
      }
      step_ok();
      count(tail_ok, "hwfq_exit");
   }

out:
   if (!swap_ok) {
      if (what[0] != '\0') {
         printf("\n    %s failed, hr=0x%08lx\n", what, (unsigned long)hr);
      }
      count(0, "hwfq_setup");
   } else {
      /* 三段每一帧的呈现方式汇总：合成与叠加各多少帧、系统答不上来多少帧。只记录，不进判据；
       * 交换链没建成时一行不写，计数全 0 不是读数 */
      printf("    hwfq mode composed=%u overlay=%u none=%u failure=%u n/a=%u\n", modes.composed, modes.overlay,
             modes.none, modes.failure, modes.na);
   }
   if (block_rtv != NULL) {
      block_rtv->lpVtbl->Release(block_rtv);
   }
   if (block != NULL) {
      block->lpVtbl->Release(block);
   }
   if (bb_rtv != NULL) {
      bb_rtv->lpVtbl->Release(bb_rtv);
   }
   if (bb != NULL) {
      bb->lpVtbl->Release(bb);
   }
   if (media != NULL) {
      media->lpVtbl->Release(media);
   }
   if (sc != NULL) {
      sc->lpVtbl->Release(sc);
   }
   if (fac != NULL) {
      fac->lpVtbl->Release(fac);
   }
   if (ad != NULL) {
      ad->lpVtbl->Release(ad);
   }
   if (dxdev1 != NULL) {
      dxdev1->lpVtbl->Release(dxdev1);
   }
   if (dxdev != NULL) {
      dxdev->lpVtbl->Release(dxdev);
   }
   if (hwnd != NULL) {
      win_retire(hwnd);
      DestroyWindow(hwnd);
      win_pump();
   }
   if (brush != NULL) {
      DeleteObject(brush);
   }
}

/* ---- -hwfq -cancel：呈现管理器排远期帧再主动取消（TEST hwfq_seg3_cancel） ----------------------------------------
 * 开发板实测：按间隔交的帧，系统要等上一笔开始显示才算得出下一笔的目标时刻，驱动队列里同一时刻
 * 至多一笔；段 3 撤窗时没显示的帧在系统自己的队列里，由系统直接丢掉，两个取消 DDI 一次也没被调。这一段改用
 * Presentation API [SDK: um/Presentation.h 的 IPresentationFactory、IPresentationManager]：每一笔自带目标时刻
 * （SetTargetTime，单位 100 ns 的中断时间），连交 HWFQC_QUEUED 笔到 400～650 ms 之后，150 ms 后用
 * CancelPresentsFrom 从第一笔起全部取消。系统已把远期翻页交进驱动队列时，取消经 CancelFlips 到达驱动。
 * 依次：取工厂（dcomp.dll 动态取，同 -presentcaps）→ IsPresentationSupported → 呈现管理器、合成面句柄与呈现面 →
 * 查 B8G8R8A8_UNORM 的 D3D11_FORMAT_SUPPORT2_DISPLAYABLE → 段 3 的窗口撤下后至少隔 1 s 再建窗口 → DirectComposition
 * 把呈现面挂到窗口的 visual 上 → 10 块 SHARED | SHARED_NTHANDLE | SHARED_DISPLAYABLE 纹理登记为呈现缓冲 → 按"尽快"
 * 交约 1 s（让 dwm 有机会把这个面提升为独立翻转）→ 排队、取消、取消后再交一笔、等目标时刻过去 → 读呈现状态统计。
 * 接口取不到、IsPresentationSupported 为 0、格式不报可显示或任一步失败时打一行
 * TEST hwfq_seg3_cancel SKIP reason=<步骤> hr=<HRESULT>，不判失败；窗口还没显示时就不显示。
 * 缓冲必须带 SHARED_DISPLAYABLE：dwm 只对可显示的缓冲做独立翻转与叠加层，不可显示的缓冲整段合成，翻页到不了驱动，
 * CancelPresentsFrom 在合成器里就做完，CancelFlips 不会被调。开发板实测：缓冲只带
 * SHARED | SHARED_NTHANDLE 时独立翻转统计 0，内核日志里这些缓冲从没进 MPO 检查；带上 SHARED_DISPLAYABLE 后独立翻转
 * 统计 19，缓冲以 kind displayable allocation 通过 MPO 检查，第 3 版翻页把它放上层 1。
 * 画面静止：每块缓冲都是同一深灰底加正中同一个 48x48 青绿方块（与 -hwfq 同色），显示的帧与被取消的帧完全相同，
 * 一帧都不动；窗口出现（先 cloak，出现即深灰）与撤下（至少显示 1 s）同 -hwfq。禁止写为整屏换色或频闪画面
 * （光敏性癫痫，P0 安全规则，见 docs/testing/display-safety.md）。 */

#define HWFQC_BUFFERS 10u          /* 呈现缓冲：屏上 1 块 + 排队 6 块 + 取消后的 1 块 + 余量 */
#define HWFQC_GAP_MS 1000u         /* 段 3 的窗口撤下到这一段的窗口出现至少隔这么久 */
#define HWFQC_WARM_MS 1000u        /* 按"尽快"交的时长 */
#define HWFQC_WARM_STEP_MS 33u     /* 按"尽快"交时两笔之间相隔 */
#define HWFQC_QUEUED 6u            /* 排到远期、随后取消的笔数 */
#define HWFQC_LEAD_MS 400u         /* 第一笔排队帧的目标时刻在交的那一刻之后这么久 */
#define HWFQC_STEP_MS 50u          /* 排队帧的目标时刻依次相隔 */
#define HWFQC_CANCEL_AFTER_MS 150u /* 交完排队帧之后等这么久再取消：系统有时间把它们交给驱动，第一笔还远没到时 */
#define HWFQC_HOLD_MS 700u         /* 取消之后再等这么久：最后一笔排队帧的目标时刻已过，呈现状态也该报齐 */
#define HWFQC_AVAIL_MS 1000u       /* 等一块缓冲可用的上限 */
#define HWFQC_ACCESS 0x3u          /* COMPOSITIONOBJECT_ALL_ACCESS [SDK: shared/dcomptypes.h] */
/* 呈现缓冲的 MiscFlags 与它的写法（写进 what 与 presentation 一行）。NT 共享是 AddBufferFromResource 的要求；
 * SHARED_DISPLAYABLE 让缓冲成为可显示分配，dwm 才会把这个面提升为独立翻转、放上叠加层 */
#define HWFQC_BUFFER_MISC                                                                                              \
   ((UINT)(D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE | D3D11_RESOURCE_MISC_SHARED_DISPLAYABLE))
#define HWFQC_BUFFER_MISC_TEXT "SHARED | SHARED_NTHANDLE | SHARED_DISPLAYABLE"

/* IID_IPresentStatusPresentStatistics [SDK: um/Presentation.h 的 uuid(C9ED2A41-79CB-435E-964E-C8553055420C)] */
DEFINE_GUID(HWFQC_IID_IPresentStatusPresentStatistics, 0xc9ed2a41, 0x79cb, 0x435e, 0x96, 0x4e, 0xc8, 0x55, 0x30, 0x55,
            0x42, 0x0c);

/* 泵消息地等 ms 毫秒（窗口不失去响应） */
static void
hwfqc_idle(uint32_t ms)
{
   const double t0 = now_ms();
   while (now_ms() - t0 < (double)ms) {
      win_pump();
      Sleep(10);
   }
}

/* 等一块呈现缓冲可用（系统不再用它）：先问 IsAvailable，不可用时泵消息地等它的可用事件，至多 HWFQC_AVAIL_MS。 */
static HRESULT
hwfqc_wait_buffer(IPresentationBuffer *buf, HANDLE ev)
{
   const double t0 = now_ms();
   for (;;) {
      boolean avail = 0;
      const HRESULT hr = buf->lpVtbl->IsAvailable(buf, &avail);
      if (FAILED(hr)) {
         return hr;
      }
      if (avail) {
         return S_OK;
      }
      if (now_ms() - t0 >= (double)HWFQC_AVAIL_MS) {
         return HRESULT_FROM_WIN32(WAIT_TIMEOUT);
      }
      if (ev != NULL) {
         (void)WaitForSingleObject(ev, 10);
      } else {
         Sleep(10);
      }
      win_pump();
   }
}

/* 交一笔：等缓冲可用 → SetBuffer → SetTargetTime → 记下这一笔的编号 → Present。失败时 *what 是出错的那一步。 */
static HRESULT
hwfqc_present(IPresentationManager *pm, IPresentationSurface *ps, IPresentationBuffer *buf, HANDLE ev, UINT64 target,
              UINT64 *id, const char **what)
{
   SystemInterruptTime t;
   HRESULT hr;
   t.value = target;
   *what = "wait for the presentation buffer to be available";
   hr = hwfqc_wait_buffer(buf, ev);
   if (SUCCEEDED(hr)) {
      *what = "IPresentationSurface::SetBuffer";
      hr = ps->lpVtbl->SetBuffer(ps, buf);
   }
   if (SUCCEEDED(hr)) {
      *what = "IPresentationManager::SetTargetTime";
      hr = pm->lpVtbl->SetTargetTime(pm, t);
   }
   if (SUCCEEDED(hr)) {
      *id = pm->lpVtbl->GetNextPresentId(pm);
      *what = "IPresentationManager::Present";
      hr = pm->lpVtbl->Present(pm);
   }
   return hr;
}

/* 呈现状态统计：排队那几笔各自最后报的状态（-1 = 没报过），以及独立翻转帧的统计条数。 */
typedef struct {
   int last[HWFQC_QUEUED];
   uint32_t total;       /* 读到的统计条数 */
   uint32_t iflip;       /* 其中独立翻转帧的条数 */
   uint32_t iflip_queued; /* 其中属于排队那几笔的条数（取消没取走、照样显示了） */
} hwfqc_stats;

/* 把系统攒下的统计读完：排队那几笔（编号 lo 起 HWFQC_QUEUED 笔）的呈现状态取最后一次报的。 */
static void
hwfqc_drain(IPresentationManager *pm, UINT64 lo, hwfqc_stats *s)
{
   for (uint32_t n = 0; n < 4096u; n++) {
      IPresentStatistics *st = NULL;
      const HRESULT hr = pm->lpVtbl->GetNextPresentStatistics(pm, &st);
      if (FAILED(hr) || st == NULL) {
         break;
      }
      s->total++;
      const PresentStatisticsKind kind = st->lpVtbl->GetKind(st);
      const UINT64 id = st->lpVtbl->GetPresentId(st);
      const int mine = id >= lo && id - lo < (UINT64)HWFQC_QUEUED;
      if (kind == PresentStatisticsKind_IndependentFlipFrame) {
         s->iflip++;
         if (mine) {
            s->iflip_queued++;
         }
      } else if (kind == PresentStatisticsKind_PresentStatus && mine) {
         IPresentStatusPresentStatistics *ps = NULL;
         if (SUCCEEDED(st->lpVtbl->QueryInterface(st, &HWFQC_IID_IPresentStatusPresentStatistics, (void **)&ps)) &&
             ps != NULL) {
            s->last[(size_t)(id - lo)] = (int)ps->lpVtbl->GetPresentStatus(ps);
            ps->lpVtbl->Release(ps);
         }
      }
      st->lpVtbl->Release(st);
   }
}

/* -hwfq -cancel：在 run_hwfq 之后运行（段 3 的窗口已撤下）。只出 PASS 或 SKIP：PASS 是排队、取消与取消后的一笔都
 * 做成；驱动有没有收到取消由内核日志的取消行判（DSP-SCAN-HWFQ:cancel 的 cancel 一条）。呈现缓冲带
 * SHARED_DISPLAYABLE（dwm 只对可显示的缓冲做独立翻转与叠加层；不带时整段合成，取消到不了驱动），建缓冲之前先查
 * B8G8R8A8_UNORM 报不报 D3D11_FORMAT_SUPPORT2_DISPLAYABLE，不报或查询失败时这一段 SKIP。 */
static void
run_hwfq_cancel(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   typedef HRESULT(WINAPI * PFN_HWFQC_CREATEFACTORY)(IUnknown *, REFIID, void **);
   typedef VOID(WINAPI * PFN_HWFQC_QIT)(PULONGLONG t);
   IPresentationFactory *pf = NULL;
   IPresentationManager *pm = NULL;
   IPresentationSurface *ps = NULL;
   IPresentationBuffer *pbuf[HWFQC_BUFFERS];
   HANDLE pev[HWFQC_BUFFERS];
   ID3D11Texture2D *tex[HWFQC_BUFFERS];
   ID3D11Texture2D *block = NULL;
   ID3D11RenderTargetView *block_rtv = NULL;
   IDXGIDevice *dxdev = NULL;
   pdc_device *dcd = NULL;
   pdc_target *dct = NULL;
   pdc_visual *dcv = NULL;
   IUnknown *dcsurf = NULL;
   HANDLE surf = NULL;
   HWND hwnd = NULL;
   HBRUSH brush = NULL;
   HMODULE dm = NULL;
   PFN_HWFQC_QIT qit = NULL;
   hwfqc_stats stats;
   uint32_t w = 0u, h = 0u, bs = DFLIP_BLOCK_MAX, nbuf = 0u, next = 0u, warm = 0u;
   LONG mx = 0, my = 0;
   boolean sup = 0, indep = 0;
   int queued_done = 0, done = 0;
   UINT64 id = 0, first = 0, last = 0;
   ULONGLONG tq = 0;
   HRESULT hr = S_OK, cancel_hr = E_PENDING, fs2_hr = E_PENDING;
   D3D11_FEATURE_DATA_FORMAT_SUPPORT2 fs2;
   int disp_fmt = 0;
   const char *what = "";

   memset(pbuf, 0, sizeof(pbuf));
   memset(pev, 0, sizeof(pev));
   memset(tex, 0, sizeof(tex));
   memset(&stats, 0, sizeof(stats));
   for (uint32_t i = 0; i < HWFQC_QUEUED; i++) {
      stats.last[i] = -1;
   }

   step_begin("hwfq: seg3 cancel via presentation manager");
   /* 工厂与支持与否：不要窗口，不支持时不开窗口 */
   what = "LoadLibrary(dcomp.dll)";
   dm = LoadLibraryA("dcomp.dll");
   hr = dm != NULL ? S_OK : HRESULT_FROM_WIN32(GetLastError());
   if (SUCCEEDED(hr)) {
      PFN_HWFQC_CREATEFACTORY cpf =
         (PFN_HWFQC_CREATEFACTORY)(void *)(uintptr_t)GetProcAddress(dm, "CreatePresentationFactory");
      what = "CreatePresentationFactory";
      hr = cpf != NULL ? cpf((IUnknown *)dev, &PCAPS_IID_IPresentationFactory, (void **)&pf)
                       : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
      if (SUCCEEDED(hr) && pf == NULL) {
         hr = E_NOINTERFACE;
      }
   }
   if (SUCCEEDED(hr)) {
      sup = pf->lpVtbl->IsPresentationSupported(pf);
      indep = pf->lpVtbl->IsPresentationSupportedWithIndependentFlip(pf);
      /* 呈现缓冲的格式能否带 SHARED_DISPLAYABLE 建：结果随 presentation 一行写出，所以与支持与否一并先查 */
      memset(&fs2, 0, sizeof(fs2));
      fs2.InFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
      fs2_hr = dev->lpVtbl->CheckFeatureSupport(dev, D3D11_FEATURE_FORMAT_SUPPORT2, &fs2, sizeof(fs2));
      disp_fmt = SUCCEEDED(fs2_hr) && (fs2.OutFormatSupport2 & (UINT)D3D11_FORMAT_SUPPORT2_DISPLAYABLE) != 0u;
      if (!sup) {
         what = "IsPresentationSupported returned 0";
         hr = S_OK;
         goto finish;
      }
   }
   if (SUCCEEDED(hr) && FAILED(fs2_hr)) {
      what = "CheckFeatureSupport(D3D11_FEATURE_FORMAT_SUPPORT2, B8G8R8A8_UNORM)";
      hr = fs2_hr;
      goto finish;
   }
   if (SUCCEEDED(hr) && !disp_fmt) {
      /* 不可显示的缓冲 dwm 只能合成，翻页与取消都到不了驱动，这一段没有意义 */
      what = "B8G8R8A8_UNORM does not report D3D11_FORMAT_SUPPORT2_DISPLAYABLE";
      hr = S_OK;
      goto finish;
   }
   if (SUCCEEDED(hr)) {
      HMODULE k = GetModuleHandleA("kernel32.dll");
      what = "QueryInterruptTimePrecise";
      qit = k != NULL ? (PFN_HWFQC_QIT)(void *)(uintptr_t)GetProcAddress(k, "QueryInterruptTimePrecise") : NULL;
      if (qit == NULL) {
         k = GetModuleHandleA("kernelbase.dll");
         qit = k != NULL ? (PFN_HWFQC_QIT)(void *)(uintptr_t)GetProcAddress(k, "QueryInterruptTimePrecise") : NULL;
      }
      hr = qit != NULL ? S_OK : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
   }
   if (SUCCEEDED(hr)) {
      what = "IPresentationFactory::CreatePresentationManager";
      hr = pf->lpVtbl->CreatePresentationManager(pf, &pm);
      if (SUCCEEDED(hr) && pm == NULL) {
         hr = E_NOINTERFACE;
      }
   }
   if (SUCCEEDED(hr)) {
      PFN_PDC_CREATESURFACEHANDLE csh =
         (PFN_PDC_CREATESURFACEHANDLE)(void *)(uintptr_t)GetProcAddress(dm, "DCompositionCreateSurfaceHandle");
      what = "DCompositionCreateSurfaceHandle";
      hr = csh != NULL ? csh((DWORD)HWFQC_ACCESS, NULL, &surf) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
   }
   if (SUCCEEDED(hr)) {
      what = "IPresentationManager::CreatePresentationSurface";
      hr = pm->lpVtbl->CreatePresentationSurface(pm, surf, &ps);
      if (SUCCEEDED(hr) && ps == NULL) {
         hr = E_NOINTERFACE;
      }
   }
   if (SUCCEEDED(hr)) {
      what = "IPresentationManager::EnablePresentStatisticsKind";
      hr = pm->lpVtbl->EnablePresentStatisticsKind(pm, PresentStatisticsKind_PresentStatus, 1);
      if (SUCCEEDED(hr)) {
         hr = pm->lpVtbl->EnablePresentStatisticsKind(pm, PresentStatisticsKind_IndependentFlipFrame, 1);
      }
   }
   if (FAILED(hr)) {
      goto finish;
   }

   /* 窗口：主显示器的矩形（DPI 感知 run_hwfq 已设），出现即深灰，同 -hwfq。段 3 的窗口撤下后先隔 1 s。 */
   {
      MONITORINFO mi;
      memset(&mi, 0, sizeof(mi));
      mi.cbSize = sizeof(mi);
      HMONITOR mon = MonitorFromWindow(NULL, MONITOR_DEFAULTTOPRIMARY);
      if (mon != NULL && GetMonitorInfoA(mon, &mi)) {
         mx = mi.rcMonitor.left;
         my = mi.rcMonitor.top;
         w = (uint32_t)(mi.rcMonitor.right - mi.rcMonitor.left);
         h = (uint32_t)(mi.rcMonitor.bottom - mi.rcMonitor.top);
      } else {
         w = (uint32_t)GetSystemMetrics(SM_CXSCREEN);
         h = (uint32_t)GetSystemMetrics(SM_CYSCREEN);
      }
   }
   if (w == 0u || h == 0u) {
      what = "primary monitor reports an empty rectangle";
      hr = E_FAIL;
      goto finish;
   }
   if (bs > w) {
      bs = w;
   }
   if (bs > h) {
      bs = h;
   }
   hwfqc_idle(HWFQC_GAP_MS);
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      brush = CreateSolidBrush(RGB(26, 26, 31));
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = brush;
      wc.lpszClassName = "d3d11probe-hwfqc";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      what = "CreateWindowEx";
      hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-hwfqc", "d3d11probe -hwfq -cancel", WS_POPUP, mx, my, (int)w,
                             (int)h, NULL, NULL, hi, NULL);
      if (hwnd == NULL) {
         hr = HRESULT_FROM_WIN32(GetLastError());
         goto finish;
      }
      dc_no_round_corners(hwnd); /* Windows 11 不切圆角，四角不留桌面 */
   }

   /* 呈现面挂到窗口的 visual 上（同 -mpoyuv 的合成面句柄写法） */
   what = "QueryInterface(IDXGIDevice)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr)) {
      PFN_PDC_CREATEDEVICE dcc = (PFN_PDC_CREATEDEVICE)(void *)(uintptr_t)GetProcAddress(dm, "DCompositionCreateDevice");
      what = "DCompositionCreateDevice";
      hr = dcc != NULL ? dcc(dxdev, &PDC_IID_IDCompositionDevice, (void **)&dcd) : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
   }
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::CreateTargetForHwnd";
      hr = dcd->lpVtbl->CreateTargetForHwnd(dcd, hwnd, TRUE, &dct);
   }
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::CreateSurfaceFromHandle";
      hr = dcd->lpVtbl->CreateSurfaceFromHandle(dcd, surf, &dcsurf);
   }
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::CreateVisual";
      hr = dcd->lpVtbl->CreateVisual(dcd, &dcv);
   }
   if (SUCCEEDED(hr) && dcv != NULL) {
      what = "IDCompositionVisual::SetContent(presentation surface)";
      hr = dcv->lpVtbl->SetContent(dcv, dcsurf);
   }
   if (SUCCEEDED(hr) && dct != NULL && dcv != NULL) {
      what = "IDCompositionTarget::SetRoot";
      hr = dct->lpVtbl->SetRoot(dct, dcv);
   }
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::Commit";
      hr = dcd->lpVtbl->Commit(dcd);
   }
   if (SUCCEEDED(hr) && (dcd == NULL || dct == NULL || dcv == NULL || dcsurf == NULL)) {
      hr = E_NOINTERFACE;
   }
   if (SUCCEEDED(hr)) {
      RECT src;
      src.left = 0;
      src.top = 0;
      src.right = (LONG)w;
      src.bottom = (LONG)h;
      what = "IPresentationSurface::SetAlphaMode(IGNORE) / SetSourceRect";
      hr = ps->lpVtbl->SetAlphaMode(ps, DXGI_ALPHA_MODE_IGNORE);
      if (SUCCEEDED(hr)) {
         hr = ps->lpVtbl->SetSourceRect(ps, &src);
      }
   }
   if (FAILED(hr)) {
      goto finish;
   }

   /* 方块纹理与呈现缓冲。缓冲要是 NT 共享的 DXGI 资源（AddBufferFromResource 的要求），并带 SHARED_DISPLAYABLE
    * （dwm 只对可显示的缓冲做独立翻转与叠加层，否则整段合成），每块画成同一幅：深灰底 + 正中的方块，只画一次 */
   {
      D3D11_TEXTURE2D_DESC td;
      const float bc[4] = { DFLIP_BLOCK_R, DFLIP_BLOCK_G, DFLIP_BLOCK_B, 1.0f };
      memset(&td, 0, sizeof(td));
      td.Width = bs;
      td.Height = bs;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (block)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &block);
      if (SUCCEEDED(hr) && block != NULL) {
         what = "CreateRenderTargetView (block)";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)block, NULL, &block_rtv);
      }
      if (SUCCEEDED(hr) && block_rtv != NULL) {
         ctx->lpVtbl->ClearRenderTargetView(ctx, block_rtv, bc);
      }
   }
   for (uint32_t i = 0; i < HWFQC_BUFFERS && SUCCEEDED(hr); i++) {
      D3D11_TEXTURE2D_DESC td;
      ID3D11RenderTargetView *rtv = NULL;
      const float bg[4] = { DFLIP_BG_R, DFLIP_BG_G, DFLIP_BG_B, 1.0f };
      memset(&td, 0, sizeof(td));
      td.Width = w;
      td.Height = h;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      td.MiscFlags = HWFQC_BUFFER_MISC;
      what = "CreateTexture2D (presentation buffer, " HWFQC_BUFFER_MISC_TEXT ")";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &tex[i]);
      if (SUCCEEDED(hr) && tex[i] != NULL) {
         what = "CreateRenderTargetView (presentation buffer)";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)tex[i], NULL, &rtv);
      }
      if (SUCCEEDED(hr) && rtv != NULL) {
         ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, bg);
         ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)tex[i], 0, (w - bs) / 2u, (h - bs) / 2u, 0,
                                            (ID3D11Resource *)block, 0, NULL);
      }
      if (rtv != NULL) {
         rtv->lpVtbl->Release(rtv);
      }
      if (SUCCEEDED(hr)) {
         what = "IPresentationManager::AddBufferFromResource";
         hr = pm->lpVtbl->AddBufferFromResource(pm, (IUnknown *)tex[i], &pbuf[i]);
         if (SUCCEEDED(hr) && pbuf[i] == NULL) {
            hr = E_NOINTERFACE;
         }
      }
      if (SUCCEEDED(hr)) {
         what = "IPresentationBuffer::GetAvailableEvent";
         hr = pbuf[i]->lpVtbl->GetAvailableEvent(pbuf[i], &pev[i]);
      }
      if (SUCCEEDED(hr)) {
         nbuf++;
      }
   }
   ctx->lpVtbl->Flush(ctx);
   if (FAILED(hr)) {
      goto finish;
   }

   /* 按"尽快"交约 1 s（目标时刻取交的那一刻，到系统处理时已过）；第一笔交成之后再显示窗口 */
   {
      const double t0 = now_ms();
      while (now_ms() - t0 < (double)HWFQC_WARM_MS) {
         ULONGLONG tn = 0;
         qit(&tn);
         hr = hwfqc_present(pm, ps, pbuf[next], pev[next], (UINT64)tn, &id, &what);
         if (FAILED(hr)) {
            goto finish;
         }
         next = (next + 1u) % nbuf;
         if (warm++ == 0u) {
            win_show_dark(hwnd);
         }
         hwfqc_idle(HWFQC_WARM_STEP_MS);
      }
   }

   /* 排队：HWFQC_QUEUED 笔的目标时刻依次是交的那一刻之后 400、450 … 650 ms */
   qit(&tq);
   for (uint32_t i = 0; i < HWFQC_QUEUED; i++) {
      const UINT64 target = (UINT64)tq + ((UINT64)HWFQC_LEAD_MS + (UINT64)HWFQC_STEP_MS * i) * 10000ull;
      hr = hwfqc_present(pm, ps, pbuf[next], pev[next], target, &id, &what);
      if (FAILED(hr)) {
         goto finish;
      }
      if (i == 0u) {
         first = id;
      }
      last = id;
      next = (next + 1u) % nbuf;
   }
   queued_done = 1;
   hwfqc_idle(HWFQC_CANCEL_AFTER_MS);
   what = "IPresentationManager::CancelPresentsFrom";
   cancel_hr = pm->lpVtbl->CancelPresentsFrom(pm, first);
   hr = cancel_hr;
   if (FAILED(hr)) {
      goto finish;
   }
   /* 取消之后再交一笔（"尽快"）：屏上那一笔由它接替、开始退役（IPresentationManager::CancelPresentsFrom 的说明） */
   qit(&tq);
   hr = hwfqc_present(pm, ps, pbuf[next], pev[next], (UINT64)tq, &id, &what);
   if (FAILED(hr)) {
      goto finish;
   }
   hwfqc_idle(HWFQC_HOLD_MS);
   done = 1;

finish:
   if (pm != NULL && queued_done) {
      hwfqc_drain(pm, first, &stats);
   }
   if (done) {
      step_ok();
   } else {
      printf(" skipped %9.3f ms\n", now_ms() - g_step_t0);
   }
   if (pf != NULL) {
      /* 行首不变（切片按 "hwfq seg3 cancel presentation: " 记这一行），缓冲的标志与格式支持接在行尾 */
      printf("    hwfq seg3 cancel presentation: supported %u, independent flip %u, buffers MiscFlags=0x%08x (%s), ",
             (unsigned)sup, (unsigned)indep, (unsigned)HWFQC_BUFFER_MISC, HWFQC_BUFFER_MISC_TEXT);
      if (SUCCEEDED(fs2_hr)) {
         printf("displayable format support %u\n", disp_fmt ? 1u : 0u);
      } else {
         printf("displayable format support n/a (CheckFeatureSupport hr=0x%08lx)\n", (unsigned long)fs2_hr);
      }
   }
   if (queued_done) {
      uint32_t n_cancel = 0u, n_skip = 0u, n_queue = 0u, n_none = 0u;
      for (uint32_t i = 0; i < HWFQC_QUEUED; i++) {
         if (stats.last[i] == (int)PresentStatus_Canceled) {
            n_cancel++;
         } else if (stats.last[i] == (int)PresentStatus_Skipped) {
            n_skip++;
         } else if (stats.last[i] == (int)PresentStatus_Queued) {
            n_queue++;
         } else {
            n_none++;
         }
      }
      printf("    hwfq seg3 cancel: warmup %u presents, queued %u presents (present ids %llu-%llu) due %u-%u ms later, "
             "CancelPresentsFrom(%llu) hr=0x%08lx; last status of the queued ids: canceled %u, skipped %u, queued %u, "
             "not reported %u; independent flip statistics %u (%u of the queued ids), %u statistics in all\n",
             warm, HWFQC_QUEUED, (unsigned long long)first, (unsigned long long)last, HWFQC_LEAD_MS,
             HWFQC_LEAD_MS + HWFQC_STEP_MS * (HWFQC_QUEUED - 1u), (unsigned long long)first, (unsigned long)cancel_hr,
             n_cancel, n_skip, n_queue, n_none, stats.iflip, stats.iflip_queued, stats.total);
   }
   if (done) {
      count(1, "hwfq_seg3_cancel");
   } else {
      printf("TEST %-14s SKIP reason=%s hr=0x%08lx\n", "hwfq_seg3_cancel", what, (unsigned long)hr);
   }

   if (ps != NULL) {
      ps->lpVtbl->Release(ps);
   }
   for (uint32_t i = 0; i < HWFQC_BUFFERS; i++) {
      if (pev[i] != NULL) {
         CloseHandle(pev[i]);
      }
      if (pbuf[i] != NULL) {
         pbuf[i]->lpVtbl->Release(pbuf[i]);
      }
      if (tex[i] != NULL) {
         tex[i]->lpVtbl->Release(tex[i]);
      }
   }
   if (block_rtv != NULL) {
      block_rtv->lpVtbl->Release(block_rtv);
   }
   if (block != NULL) {
      block->lpVtbl->Release(block);
   }
   if (pm != NULL) {
      pm->lpVtbl->Release(pm);
   }
   if (pf != NULL) {
      pf->lpVtbl->Release(pf);
   }
   if (dcsurf != NULL) {
      dcsurf->lpVtbl->Release(dcsurf);
   }
   if (dcv != NULL) {
      dcv->lpVtbl->Release(dcv);
   }
   if (dct != NULL) {
      dct->lpVtbl->Release(dct);
   }
   if (dcd != NULL) {
      dcd->lpVtbl->Release(dcd);
   }
   if (dxdev != NULL) {
      dxdev->lpVtbl->Release(dxdev);
   }
   if (surf != NULL) {
      CloseHandle(surf);
   }
   if (hwnd != NULL) {
      if (warm != 0u) {
         win_retire(hwnd); /* 显示过：至少显示 1 s 再撤 */
      }
      DestroyWindow(hwnd);
      win_pump();
   }
   if (brush != NULL) {
      DeleteObject(brush);
   }
   /* dcomp.dll 装上不卸（同 -presentcaps）：进程马上退出 */
}

/* ---- -vrr / -pdur：带撕裂许可的直接翻转，以及呈现时长的查询与设置 -------------------------------------------
 * 两个模式共用 -dflip 的窗口与画面：盖住主显示器的无边框窗口（WS_POPUP，建窗前设 per-monitor DPI 感知），
 * 翻页模型交换链（3 缓冲、B8G8R8A8_UNORM、FLIP_DISCARD、窗口化，尺寸等于显示器矩形），固定深灰底
 * 0.10,0.10,0.12 加一个 48x48 青绿方块 0.00,0.80,0.70 按时间水平平移。每帧只有方块在动，不做整屏换色、
 * 条纹或棋盘格（P0 防闪烁规则，见 docs/testing/display-safety.md），画面与 -dflip 相同。
 * -vrr 把交换链建成带 DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING，每帧 Present(0, DXGI_PRESENT_ALLOW_TEARING)，
 * 帧间按 49、52、55、58 帧每秒四档轮换（每档 -seconds 秒，缺省 2 秒）。四档都在常见 Adaptive-Sync 范围
 * 48~60 Hz 之内：低于显示器最低频率的帧率会被最长帧截断，不用作判据。
 * -pdur 取 IDXGISwapChainMedia（DXGI 1.3，经 dxgi1_6.h 带进来）：先对四个时长查 CheckPresentDurationSupport，
 * 再把第一个值的 ClosestSmallerDuration 设为呈现时长，以 24 帧每秒提交 -seconds 秒，最后复位成 0。
 * 判据：-vrr 只看 Present 有没有失败（随帧刷新的效果由板上的另一组判据判）；-pdur 看四次查询都返回 S_OK，
 * 设置了时长时间隔中位数与那个值与相差不超过 2%。 */

#define VRR_BANDS 4u             /* -vrr 的帧率档数：49、52、55、58 帧每秒 */
#define VRR_MAX_SAMPLES 4096u    /* 每档保留的帧统计样本数（更长的运行只算前这么多） */
#define PDUR_FPS 24u             /* -pdur 设了呈现时长之后的提交帧率 */
#define PDUR_TOLERANCE_PCT 2u    /* 间隔中位数与呈现时长允许的相对差（百分比） */

/* 窗口、交换链与画面对象。-vrr 与 -pdur 共用，字段与 -dflip 的局部变量一一对应。 */
typedef struct {
   HWND hwnd;
   HBRUSH brush;
   IDXGISwapChain *sc;
   ID3D11Texture2D *bb, *block;
   ID3D11RenderTargetView *bb_rtv, *block_rtv;
   IDXGIDevice *dxdev;
   IDXGIAdapter *ad;
   IDXGIFactory *fac;
   uint32_t w, h, bs;
   LONG mx, my;
} vrr_scene;

/* 一段的帧计数与帧统计：Present 次数与失败、取统计成功与失败的帧数，以及相邻两次统计之间的
 * PresentCount 增量与 SyncQPCTime 间隔（微秒）。只保留前 VRR_MAX_SAMPLES 个样本。 */
typedef struct {
   uint32_t presents;
   uint32_t present_fail;
   uint32_t fail_frame;
   HRESULT last_hr;
   uint32_t stats_ok;
   uint32_t stats_bad;
   int prev_valid;
   UINT prev_present;
   LARGE_INTEGER prev_sync_qpc;
   double step[VRR_MAX_SAMPLES];
   double interval_us[VRR_MAX_SAMPLES];
   uint32_t samples;
} vrr_frames;

static int
vrr_cmp_double(const void *a, const void *b)
{
   const double x = *(const double *)a;
   const double y = *(const double *)b;
   return (x < y) ? -1 : (x > y) ? 1 : 0;
}

/* 中位数，顺带把数组排好序（调用方之后不再按原顺序用它）。没有样本时返回 0。 */
static double
vrr_median(double *v, uint32_t n)
{
   if (n == 0u) {
      return 0.0;
   }
   qsort(v, n, sizeof(v[0]), vrr_cmp_double);
   return (n & 1u) ? v[(size_t)(n / 2u)] : 0.5 * (v[(size_t)(n / 2u - 1u)] + v[(size_t)(n / 2u)]);
}

/* 每帧取一次帧统计并算与上一帧的增量：PresentCount 的增量是两次取样之间的 Present 次数，
 * SyncQPCTime 的间隔是那几次 Present 在屏幕上生效的时间差。统计不连续时这一帧不进样本。 */
static void
vrr_sample(IDXGISwapChain *sc, vrr_frames *st)
{
   DXGI_FRAME_STATISTICS fs;
   memset(&fs, 0, sizeof(fs));
   if (FAILED(sc->lpVtbl->GetFrameStatistics(sc, &fs))) {
      st->stats_bad++;
      st->prev_valid = 0;
      return;
   }
   st->stats_ok++;
   if (st->prev_valid && fs.PresentCount >= st->prev_present && fs.SyncQPCTime.QuadPart >= st->prev_sync_qpc.QuadPart) {
      const UINT dp = fs.PresentCount - st->prev_present;
      if (dp >= 1u && st->samples < VRR_MAX_SAMPLES) {
         st->step[st->samples] = (double)dp;
         st->interval_us[st->samples] = (double)(fs.SyncQPCTime.QuadPart - st->prev_sync_qpc.QuadPart) * 1000000.0 /
                                        (double)g_qpf.QuadPart;
         st->samples++;
      }
   }
   st->prev_present = fs.PresentCount;
   st->prev_sync_qpc = fs.SyncQPCTime;
   st->prev_valid = 1;
}

/* 按目标时刻对齐：还剩 2 ms 以上时 Sleep(1)，余下用 QPC 空转（Sleep 的精度只有 1~16 ms，帧率会偏）。 */
static void
vrr_wait_until(double target_ms)
{
   for (;;) {
      const double el = now_ms();
      if (el >= target_ms) {
         return;
      }
      if (target_ms - el > 2.0) {
         Sleep(1);
      } else {
         SwitchToThread();
      }
   }
}

/* 窗口 + 交换链 + 方块纹理。flags 里带 DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING 时交换链接受撕裂许可。
 * 返回 1 = 建成（此时调用 vrr_scene_close 收尾），0 = 没建成（原因已打，vrr_scene_close 仍然可以调用）。 */
static int
vrr_scene_open(vrr_scene *s, ID3D11Device *dev, ID3D11DeviceContext *ctx, const char *tag, UINT flags)
{
   char step[96], cls[64];
   HRESULT hr = S_OK;
   const char *what = "";

   memset(s, 0, sizeof(*s));
   s->bs = DFLIP_BLOCK_MAX;

   /* 建窗口之前设 DPI 感知：窗口与交换链按主显示器的物理像素，否则缩放不是 100% 时交换链被 DWM 放大 */
   {
      DWORD gle = 0;
      const int lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 2) {
         printf("    %s dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)\n", tag);
      } else if (lvl == 1) {
         printf("    %s dpi system aware (SetProcessDPIAware fallback)\n", tag);
      } else {
         printf("    %s dpi n/a (gle=%lu)\n", tag, (unsigned long)gle);
      }
   }

   snprintf(step, sizeof(step), "%s: primary monitor borderless window", tag);
   step_begin(step);
   {
      MONITORINFO mi;
      memset(&mi, 0, sizeof(mi));
      mi.cbSize = sizeof(mi);
      HMONITOR mon = MonitorFromWindow(NULL, MONITOR_DEFAULTTOPRIMARY);
      if (mon != NULL && GetMonitorInfoA(mon, &mi)) {
         s->mx = mi.rcMonitor.left;
         s->my = mi.rcMonitor.top;
         s->w = (uint32_t)(mi.rcMonitor.right - mi.rcMonitor.left);
         s->h = (uint32_t)(mi.rcMonitor.bottom - mi.rcMonitor.top);
      } else {
         s->w = (uint32_t)GetSystemMetrics(SM_CXSCREEN);
         s->h = (uint32_t)GetSystemMetrics(SM_CYSCREEN);
      }
   }
   if (s->w == 0u || s->h == 0u) {
      step_fail("primary monitor reports an empty rectangle");
      return 0;
   }
   if (s->bs > s->w) {
      s->bs = s->w;
   }
   if (s->bs > s->h) {
      s->bs = s->h;
   }
   /* 窗口类背景刷与首帧底色同色（深灰 26,26,31），窗口出现到第一帧之间不出现白底 */
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      s->brush = CreateSolidBrush(RGB(26, 26, 31));
      snprintf(cls, sizeof(cls), "d3d11probe-%s", tag);
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = s->brush;
      wc.lpszClassName = cls;
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      s->hwnd = CreateWindowExA(WS_EX_TOPMOST, cls, tag, WS_POPUP, s->mx, s->my, (int)s->w, (int)s->h, NULL, NULL, hi, NULL);
      if (s->hwnd == NULL) {
         step_fail("CreateWindowEx failed");
         printf("    gle=%lu\n", (unsigned long)GetLastError());
         return 0;
      }
      dc_no_round_corners(s->hwnd); /* Windows 11 不切圆角，四角不留桌面 */
      step_ok();
   }

   /* 设备 → 适配器 → 工厂；类型 19/28 与硬件合成标志只记录（-dflip 同款） */
   snprintf(step, sizeof(step), "%s: adapter caps and factory", tag);
   step_begin(step);
   what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&s->dxdev);
   if (SUCCEEDED(hr) && s->dxdev != NULL) {
      hr = s->dxdev->lpVtbl->GetAdapter(s->dxdev, &s->ad);
   }
   if (SUCCEEDED(hr) && s->ad != NULL) {
      hr = s->ad->lpVtbl->GetParent(s->ad, &IID_IDXGIFactory, (void **)&s->fac);
   }
   printf("\n    %s window  borderless primary monitor %ux%u at (%ld,%ld)", tag, s->w, s->h, (long)s->mx, (long)s->my);
   pcaps_flip_caps(s->ad);
   if (FAILED(hr) || s->fac == NULL) {
      step_fail("device adapter / factory unavailable");
      return 0;
   }
   step_ok();

   /* 翻页模型交换链：3 缓冲、B8G8R8A8_UNORM、单采样、窗口化，尺寸等于客户区（= 显示器矩形） */
   snprintf(step, sizeof(step), "%s: flip-model swapchain", tag);
   step_begin(step);
   {
      DXGI_SWAP_CHAIN_DESC sd;
      memset(&sd, 0, sizeof(sd));
      sd.BufferDesc.Width = s->w;
      sd.BufferDesc.Height = s->h;
      sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      sd.SampleDesc.Count = 1;
      sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      sd.BufferCount = 3;
      sd.OutputWindow = s->hwnd;
      sd.Windowed = TRUE;
      sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
      sd.Flags = flags;
      what = "CreateSwapChain (FLIP_DISCARD, 3 buffers)";
      hr = s->fac->lpVtbl->CreateSwapChain(s->fac, (IUnknown *)dev, &sd, &s->sc);
   }
   if (SUCCEEDED(hr) && s->sc != NULL) {
      what = "GetBuffer(0)";
      hr = s->sc->lpVtbl->GetBuffer(s->sc, 0, &IID_ID3D11Texture2D, (void **)&s->bb);
   }
   if (SUCCEEDED(hr) && s->bb != NULL) {
      what = "CreateRenderTargetView (back buffer)";
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)s->bb, NULL, &s->bb_rtv);
   }
   if (SUCCEEDED(hr)) {
      D3D11_TEXTURE2D_DESC td;
      const float bc[4] = { DFLIP_BLOCK_R, DFLIP_BLOCK_G, DFLIP_BLOCK_B, 1.0f };
      memset(&td, 0, sizeof(td));
      td.Width = s->bs;
      td.Height = s->bs;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (block)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &s->block);
      if (SUCCEEDED(hr) && s->block != NULL) {
         what = "CreateRenderTargetView (block)";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)s->block, NULL, &s->block_rtv);
      }
      if (SUCCEEDED(hr) && s->block_rtv != NULL) {
         ctx->lpVtbl->ClearRenderTargetView(ctx, s->block_rtv, bc); /* 方块整块同一颜色，只清一次 */
      }
   }
   if (FAILED(hr) || s->sc == NULL || s->bb_rtv == NULL || s->block_rtv == NULL) {
      step_fail("swapchain / back buffer / block texture setup failed");
      if (what[0] != '\0') {
         printf("\n    %s failed, hr=0x%08lx\n", what, (unsigned long)hr);
      }
      return 0;
   }
   printf("\n    %s swapchain %ux%u buffers=3 format=B8G8R8A8_UNORM sample=1 flip=FLIP_DISCARD windowed=1%s", tag, s->w, s->h,
          (flags & DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING) ? " tearing=1" : "");
   printf("\n    %s picture  background=0.10,0.10,0.12 block=%ux%u color=0.00,0.80,0.70 speed=%.0f px/s\n", tag, s->bs, s->bs,
          DFLIP_SPEED_PX_S);
   step_ok();
   return 1;
}

/* 撤窗与释放：先隐藏窗口（至少显示 1 秒），再按视图、纹理、交换链、工厂、适配器、设备的顺序释放，
 * 最后销毁窗口与背景刷。没建成的部分跳过。 */
static void
vrr_scene_close(vrr_scene *s)
{
   if (s->hwnd != NULL) {
      win_retire(s->hwnd);
   }
   if (s->block_rtv != NULL) {
      s->block_rtv->lpVtbl->Release(s->block_rtv);
   }
   if (s->block != NULL) {
      s->block->lpVtbl->Release(s->block);
   }
   if (s->bb_rtv != NULL) {
      s->bb_rtv->lpVtbl->Release(s->bb_rtv);
   }
   if (s->bb != NULL) {
      s->bb->lpVtbl->Release(s->bb);
   }
   if (s->sc != NULL) {
      s->sc->lpVtbl->Release(s->sc);
   }
   if (s->fac != NULL) {
      s->fac->lpVtbl->Release(s->fac);
   }
   if (s->ad != NULL) {
      s->ad->lpVtbl->Release(s->ad);
   }
   if (s->dxdev != NULL) {
      s->dxdev->lpVtbl->Release(s->dxdev);
   }
   if (s->hwnd != NULL) {
      DestroyWindow(s->hwnd);
      win_pump();
   }
   if (s->brush != NULL) {
      DeleteObject(s->brush);
   }
   memset(s, 0, sizeof(*s));
}

/* 一档的帧循环：按 period_ms 对齐地提交 Present(sync_interval, present_flags)，每帧整窗清成固定底色、
 * 把方块拷到 (x, y)，之后取一次帧统计。到 band_ms 停（至少 1 帧）。Present 失败即早停并记下第几帧。 */
static void
vrr_band_run(vrr_scene *s, ID3D11DeviceContext *ctx, double band_ms, double period_ms, UINT sync_interval, UINT present_flags,
             vrr_frames *st)
{
   const float bg[4] = { DFLIP_BG_R, DFLIP_BG_G, DFLIP_BG_B, 1.0f };
   const uint32_t range = s->w > s->bs ? s->w - s->bs : 0u;
   const int y = (int)((s->h - s->bs) / 2u);
   const double t_base = now_ms();
   double el;

   memset(st, 0, sizeof(*st));
   for (;;) {
      const int x = (int)dflip_block_x(range, el = now_ms() - t_base);

      ctx->lpVtbl->ClearRenderTargetView(ctx, s->bb_rtv, bg);
      ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)s->bb, 0, (UINT)x, (UINT)y, 0, (ID3D11Resource *)s->block, 0,
                                         NULL);
      st->last_hr = s->sc->lpVtbl->Present(s->sc, sync_interval, present_flags);
      st->presents++;
      if (FAILED(st->last_hr)) {
         st->present_fail++;
         st->fail_frame = st->presents;
         break;
      }
      vrr_sample(s->sc, st);
      win_pump();
      if (el >= band_ms && st->presents >= 1u) {
         break;
      }
      vrr_wait_until(t_base + (double)st->presents * period_ms);
   }
}

/* 一档的汇总行与判据：至少 1 帧、Present 没有失败。间隔相符的比例只记录（随帧刷新的效果由板上另判）。 */
static int
vrr_band_result(const char *name, unsigned fps, unsigned seconds, vrr_frames *st)
{
   const double step_med = vrr_median(st->step, st->samples);
   const double int_med = vrr_median(st->interval_us, st->samples);
   const int ok = st->presents >= 1u && st->present_fail == 0u && SUCCEEDED(st->last_hr);

   printf("    vrr band %u fps for %u s: presents %u, stats %u, present count step median %.0f, sync qpc interval "
          "median %.1f us, samples %u, present failures %u",
          fps, seconds, st->presents, st->stats_ok, step_med, int_med, st->samples, st->present_fail);
   if (st->stats_bad != 0u) {
      printf(", stats failures %u (not sampled)", st->stats_bad);
   }
   printf("\n");
   if (!ok) {
      printf("    vrr band %u fps FAIL: presents %u, present failures %u at frame %u, last hr=0x%08lx\n", fps, st->presents,
             st->present_fail, st->fail_frame, (unsigned long)st->last_hr);
   }
   count(ok, name);
   return ok;
}

/* -vrr：带撕裂许可的直接翻转，四档帧率轮换。判据只看 Present 有没有失败。 */
static void
run_vrr(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   static const unsigned bands[VRR_BANDS] = { 49u, 52u, 55u, 58u };
   static const char *const names[VRR_BANDS] = { "vrr_49", "vrr_52", "vrr_55", "vrr_58" };
   vrr_scene scene;
   vrr_frames *st;
   unsigned i;
   int swap_ok = 0, tearing = -1;
   HRESULT hr = S_OK;

   memset(&scene, 0, sizeof(scene));

   /* 系统有没有打开带撕裂许可的呈现（DXGI 1.5 的 IDXGIFactory5）；只记录，不建成时的原因由 CreateSwapChain 的 hr 给 */
   {
      IDXGIFactory5 *f5 = NULL;
      IDXGIFactory *f1 = NULL;
      if (SUCCEEDED(dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&scene.dxdev)) && scene.dxdev != NULL &&
          SUCCEEDED(scene.dxdev->lpVtbl->GetAdapter(scene.dxdev, &scene.ad)) && scene.ad != NULL &&
          SUCCEEDED(scene.ad->lpVtbl->GetParent(scene.ad, &IID_IDXGIFactory, (void **)&f1)) && f1 != NULL) {
         if (SUCCEEDED(f1->lpVtbl->QueryInterface(f1, &IID_IDXGIFactory5, (void **)&f5))) {
            BOOL data = FALSE;
            hr = f5->lpVtbl->CheckFeatureSupport(f5, DXGI_FEATURE_PRESENT_ALLOW_TEARING, &data, (UINT)sizeof(data));
            tearing = (SUCCEEDED(hr) && data) ? 1 : 0;
            printf("\n    vrr tearing supported=%d (IDXGIFactory5 DXGI_FEATURE_PRESENT_ALLOW_TEARING hr=0x%08lx)", tearing,
                   (unsigned long)hr);
         }
         if (f5 != NULL) {
            f5->lpVtbl->Release(f5);
         }
         f1->lpVtbl->Release(f1);
      }
      if (scene.ad != NULL) {
         scene.ad->lpVtbl->Release(scene.ad);
         scene.ad = NULL;
      }
      if (scene.dxdev != NULL) {
         scene.dxdev->lpVtbl->Release(scene.dxdev);
         scene.dxdev = NULL;
      }
      if (tearing < 0) {
         printf("\n    vrr tearing supported=n/a (IDXGIFactory5 not available)");
      }
      printf("\n");
   }

   if (!vrr_scene_open(&scene, dev, ctx, "vrr", DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING)) {
      count(0, "vrr_setup");
      goto out;
   }
   swap_ok = 1;
   win_show_dark(scene.hwnd);
   win_pump();

   st = (vrr_frames *)calloc(1, sizeof(*st));
   if (st == NULL) {
      printf("\n    vrr FAIL: cannot allocate the frame statistics of a band\n");
      for (i = 0; i < VRR_BANDS; i++) {
         count(0, names[i]);
      }
      goto out;
   }

   for (i = 0; i < VRR_BANDS; i++) {
      char step[96];
      snprintf(step, sizeof(step), "vrr: band %u fps for %u s", bands[i], g_mpo_seconds);
      step_begin(step);
      vrr_band_run(&scene, ctx, (double)g_mpo_seconds * 1000.0, 1000.0 / (double)bands[i], 0, DXGI_PRESENT_ALLOW_TEARING, st);
      if (SUCCEEDED(st->last_hr)) {
         step_ok();
      } else {
         char msg[128];
         snprintf(msg, sizeof(msg), "band %u fps Present failed at frame %u, hr=0x%08lx (early stop)", bands[i],
                  st->fail_frame, (unsigned long)st->last_hr);
         step_fail(msg);
      }
      vrr_band_result(names[i], bands[i], g_mpo_seconds, st);
   }
   free(st);

out:
   if (!swap_ok) {
      printf("\n    vrr setup failed: the window or the swapchain was not built (see the step above)\n");
   }
   vrr_scene_close(&scene);
}

/* -pdur：呈现时长的查询与设置。四次查询都返回 S_OK 才过；设了时长时间隔中位数与那个值相差不超过 2%。 */
static void
run_pdur(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   static const UINT durations[4] = { 416667u, 417083u, 333333u, 200000u };
   vrr_scene scene;
   IDXGISwapChainMedia *media = NULL;
   vrr_frames *st = NULL;
   UINT first_smaller = 0;
   int swap_ok = 0, query_ok = 1, i, duration_set = 0;
   HRESULT hr;
   char msg[160];

   memset(&scene, 0, sizeof(scene));
   if (!vrr_scene_open(&scene, dev, ctx, "pdur", 0)) {
      count(0, "pdur_setup");
      goto out;
   }
   swap_ok = 1;
   win_show_dark(scene.hwnd);
   win_pump();

   step_begin("pdur: IDXGISwapChainMedia");
   hr = scene.sc->lpVtbl->QueryInterface(scene.sc, &IID_IDXGISwapChainMedia, (void **)&media);
   printf("\n    pdur media QueryInterface(IDXGISwapChainMedia)=0x%08lx\n", (unsigned long)hr);
   if (FAILED(hr) || media == NULL) {
      snprintf(msg, sizeof(msg), "IDXGISwapChainMedia not available, hr=0x%08lx (no present duration can be queried or set)",
               (unsigned long)hr);
      step_fail(msg);
      count(0, "pdur_query");
      count_skip("pdur_present");
      goto out;
   }
   step_ok();

   /* 四个时长各查一次：ClosestSmallerDuration / ClosestLargerDuration 原样打印（100 ns） */
   step_begin("pdur: CheckPresentDurationSupport");
   for (i = 0; i < 4; i++) {
      UINT smaller = 0, larger = 0;

      hr = media->lpVtbl->CheckPresentDurationSupport(media, durations[i], &smaller, &larger);
      printf("    pdur query duration %u: hr=0x%08lx smaller %u larger %u\n", durations[i], (unsigned long)hr, smaller, larger);
      if (i == 0) {
         first_smaller = smaller;
      }
      if (hr != S_OK) {
         query_ok = 0;
      }
   }
   if (query_ok) {
      step_ok();
   } else {
      step_fail("CheckPresentDurationSupport failed for at least one duration (the hr is on its pdur query line)");
   }
   count(query_ok, "pdur_query");

   /* 第一个值没有可达的更小时长时不设：现在的三个用户态驱动一律回 0/0，这一项记 SKIP */
   if (first_smaller == 0u) {
      printf("    pdur set skipped: the user-mode driver answers smaller 0 for %u, so there is no present duration to set\n",
             durations[0]);
      count_skip("pdur_present");
      goto out;
   }

   step_begin("pdur: SetPresentDuration and a 24 fps segment");
   hr = media->lpVtbl->SetPresentDuration(media, first_smaller);
   printf("    pdur set duration %u: hr=0x%08lx\n", first_smaller, (unsigned long)hr);
   if (FAILED(hr)) {
      snprintf(msg, sizeof(msg), "SetPresentDuration(%u) failed, hr=0x%08lx", first_smaller, (unsigned long)hr);
      step_fail(msg);
      count(0, "pdur_present");
      goto out;
   }
   duration_set = 1;
   st = (vrr_frames *)calloc(1, sizeof(*st));
   if (st == NULL) {
      step_fail("cannot allocate the frame statistics");
      count(0, "pdur_present");
      goto out;
   }
   vrr_band_run(&scene, ctx, (double)g_mpo_seconds * 1000.0, 1000.0 / (double)PDUR_FPS, 1, 0, st);
   {
      const double want_us = (double)first_smaller / 10.0;
      const double med_us = vrr_median(st->interval_us, st->samples);
      const double diff = med_us - want_us;
      const double pct = (want_us > 0.0) ? (100.0 * (diff < 0.0 ? -diff : diff) / want_us) : 100.0;
      const int ok = SUCCEEDED(st->last_hr) && st->presents >= 1u && st->present_fail == 0u && st->samples >= 2u &&
                     pct <= (double)PDUR_TOLERANCE_PCT;

      printf("    pdur present %u fps for %u s: presents %u, stats %u, sync qpc interval median %.1f us (want %.1f us "
             "from smaller %u, diff %.2f%%), samples %u, present failures %u\n",
             PDUR_FPS, g_mpo_seconds, st->presents, st->stats_ok, med_us, want_us, first_smaller, pct, st->samples,
             st->present_fail);
      if (!ok) {
         printf("    pdur present FAIL: presents %u, samples %u (need at least 2), interval median %.1f us (want %.1f us "
                "+-%u%%), present failures %u, last hr=0x%08lx\n",
                st->presents, st->samples, med_us, want_us, PDUR_TOLERANCE_PCT, st->present_fail,
                (unsigned long)st->last_hr);
      }
      if (ok) {
         step_ok();
      } else {
         step_fail("the interval median does not match the set present duration (see the pdur present line)");
      }
      count(ok, "pdur_present");
   }

out:
   /* 设过呈现时长才复位（复位失败只记录） */
   if (media != NULL && duration_set) {
      hr = media->lpVtbl->SetPresentDuration(media, 0);
      printf("\n    pdur reset duration 0: hr=0x%08lx\n", (unsigned long)hr);
   }
   if (media != NULL) {
      media->lpVtbl->Release(media);
   }
   free(st);
   if (!swap_ok) {
      printf("\n    pdur setup failed: the window or the swapchain was not built (see the step above)\n");
   }
   vrr_scene_close(&scene);
}

/* ---- -mpo：叠加平面的屏上探针 ------------------------------------------------------------------------------
 * 在指定显示器正中开一个不盖满屏的无边框窗口 + 翻页模型交换链（3 缓冲、B8G8R8A8_UNORM、FLIP_DISCARD），
 * 让 dwm 有机会把窗口提升到叠加平面（DXGI 1.2 表的三个叠加入口由用户态驱动实现）。先逐个输出记
 * IDXGIOutput2::SupportsOverlays 与 IDXGIOutput3::CheckOverlaySupport(B8G8R8A8_UNORM) 的标志；接口取不到时
 * 打 n/a。移动段方块按时间水平平移（约 220 像素/秒），静止段方块停在窗口正中。每秒取一次
 * IDXGISwapChainMedia::GetFrameStatisticsMedia 的 CompositionMode，只记录、不进判据。
 * 画面仅有固定深灰底和一个 48x48 青绿方块在动，不做整屏换色、条纹或棋盘格（P0 防闪烁规则，见
 * docs/testing/display-safety.md）。判据：交换链建成、两段各至少 1 帧、Present 不失败。 */

#define MPO_MAX_MONITORS 8u      /* 枚举显示器与适配器输出的上限（板上一台电脑最多接两个口） */
#define MPO_MAX_OUTPUTS 8u
#define MPO_BLOCK_MAX 48u        /* 方块边长上限（防闪烁规则上限 64） */
#define MPO_SPEED_PX_S 220.0     /* 移动段的水平平移速度（像素/秒） */
#define MPO_BG_R 0.10f           /* 固定底色 0.10,0.10,0.12，显示值约 26,26,31 */
#define MPO_BG_G 0.10f
#define MPO_BG_B 0.12f
#define MPO_BLOCK_R 0.00f        /* 方块固定青绿 0.00,0.80,0.70，显示值约 0,204,179 */
#define MPO_BLOCK_G 0.80f
#define MPO_BLOCK_B 0.70f

typedef struct {
   RECT rc;
   int primary;
} mpo_monitor;

typedef struct {
   mpo_monitor m[MPO_MAX_MONITORS];
   unsigned n;
} mpo_monitor_list;

/* EnumDisplayMonitors 的回调：按枚举顺序记下每个显示器的矩形与是否主屏。取不到信息就跳过 */
static BOOL CALLBACK
mpo_monitor_cb(HMONITOR mon, HDC dc, LPRECT rc, LPARAM lp)
{
   mpo_monitor_list *list = (mpo_monitor_list *)(uintptr_t)lp;
   MONITORINFO mi;
   (void)dc;
   (void)rc;
   if (list->n >= MPO_MAX_MONITORS) {
      return FALSE;
   }
   memset(&mi, 0, sizeof(mi));
   mi.cbSize = sizeof(mi);
   if (!GetMonitorInfoA(mon, &mi)) {
      return TRUE;
   }
   list->m[list->n].rc = mi.rcMonitor;
   list->m[list->n].primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
   list->n++;
   return TRUE;
}

/* 方块左上角的 x：按段内时间在 [0, 宽 - 边长] 里往返。按时间而不按帧算，帧率变化时速度不变 */
static uint32_t
mpo_block_x(uint32_t range, double ms)
{
   if (range == 0u) {
      return 0u;
   }
   const double span = 2.0 * (double)range;
   const double p = fmod(MPO_SPEED_PX_S * ms / 1000.0, span);
   return (uint32_t)(p <= (double)range ? p : span - p);
}

/* 逐个输出一行能力：SupportsOverlays 与 CheckOverlaySupport(B8G8R8A8_UNORM) 的标志。
 * 这是记录，不判失败；取不到的接口打 n/a。返回枚举到的输出个数。 */
static unsigned
mpo_print_outputs(IDXGIAdapter *ad, ID3D11Device *dev)
{
   unsigned n = 0;
   if (ad == NULL) {
      return 0u;
   }
   for (UINT i = 0; i < MPO_MAX_OUTPUTS; i++) {
      IDXGIOutput *out = NULL;
      IDXGIOutput2 *o2 = NULL;
      IDXGIOutput3 *o3 = NULL;
      DXGI_OUTPUT_DESC od;
      HRESULT chr = E_NOINTERFACE;
      UINT flags = 0u;
      int supports = -1;
      char name[64] = "?";

      if (FAILED(ad->lpVtbl->EnumOutputs(ad, i, &out)) || out == NULL) {
         break;
      }
      memset(&od, 0, sizeof(od));
      out->lpVtbl->GetDesc(out, &od);
      wdesc_to_utf8(od.DeviceName, name, sizeof(name));
      if (SUCCEEDED(out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput2, (void **)&o2)) && o2 != NULL) {
         supports = o2->lpVtbl->SupportsOverlays(o2) ? 1 : 0;
      }
      if (SUCCEEDED(out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput3, (void **)&o3)) && o3 != NULL) {
         chr = o3->lpVtbl->CheckOverlaySupport(o3, DXGI_FORMAT_B8G8R8A8_UNORM, (IUnknown *)dev, &flags);
      }
      printf("\n    mpo output[%u] \"%s\" %ldx%ld at (%ld,%ld)", n, name,
             (long)(od.DesktopCoordinates.right - od.DesktopCoordinates.left),
             (long)(od.DesktopCoordinates.bottom - od.DesktopCoordinates.top), (long)od.DesktopCoordinates.left,
             (long)od.DesktopCoordinates.top);
      if (supports < 0) {
         printf(" IDXGIOutput2::SupportsOverlays=n/a");
      } else {
         printf(" IDXGIOutput2::SupportsOverlays=%d", supports);
      }
      if (o3 == NULL) {
         printf(" IDXGIOutput3::CheckOverlaySupport(B8G8R8A8_UNORM)=n/a");
      } else if (FAILED(chr)) {
         printf(" IDXGIOutput3::CheckOverlaySupport(B8G8R8A8_UNORM)=0x%08lx flags=n/a", (unsigned long)chr);
      } else {
         printf(" IDXGIOutput3::CheckOverlaySupport(B8G8R8A8_UNORM)=0x%08lx flags=0x%x", (unsigned long)chr, flags);
      }
      if (o3 != NULL) {
         o3->lpVtbl->Release(o3);
      }
      if (o2 != NULL) {
         o2->lpVtbl->Release(o2);
      }
      out->lpVtbl->Release(out);
      n++;
   }
   return n;
}

/* 一段的帧循环：每帧整窗清成固定底色 + 把方块纹理拷到 (x, y) + Present(1,0) + Sleep 16 ms。
 * still = 0 时方块按时间平移，still = 1 时停在正中。段长按时间算，至少 1 帧；每秒采一次叠加模式。
 * 返回最后一次 Present 的 HRESULT。 */
static HRESULT
mpo_segment(IDXGISwapChain *sc, IDXGISwapChainMedia *media, ID3D11DeviceContext *ctx, ID3D11Resource *bb,
            ID3D11RenderTargetView *bb_rtv, ID3D11Resource *block, uint32_t w, uint32_t h, uint32_t bs,
            double t_base_ms, uint32_t dur_ms, int still, uint32_t *frames, mpo_modes *modes)
{
   const float bg[4] = { MPO_BG_R, MPO_BG_G, MPO_BG_B, 1.0f };
   const uint32_t range = w > bs ? w - bs : 0u;
   const uint32_t still_x = (w - bs) / 2u;
   const uint32_t still_y = (h - bs) / 2u;
   LARGE_INTEGER t0;
   HRESULT hr = S_OK;
   uint32_t n = 0;
   uint32_t next_sample = 1000u;

   QueryPerformanceCounter(&t0);
   for (;;) {
      LARGE_INTEGER now;
      QueryPerformanceCounter(&now);
      const double el = (double)(now.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
      const int x = (int)(still ? still_x : mpo_block_x(range, t_base_ms + el));
      const int y = (int)(still ? still_y : (h - bs) / 2u);

      /* 采样放在 Present 之前：段末那一帧也能带上一次采样 */
      if (el >= (double)next_sample) {
         mpo_sample_mode("mpo", media, modes);
         next_sample += 1000u;
      }
      ctx->lpVtbl->ClearRenderTargetView(ctx, bb_rtv, bg);
      ctx->lpVtbl->CopySubresourceRegion(ctx, bb, 0, (UINT)x, (UINT)y, 0, block, 0, NULL);
      hr = sc->lpVtbl->Present(sc, 1, 0);
      n++;
      win_pump();
      Sleep(16);
      if (FAILED(hr) || (el >= (double)dur_ms && n >= 1u)) {
         break;
      }
   }
   *frames = n;
   return hr;
}

/* 一段的判据：Present 失败时写段名与 HRESULT，失败即早停 */
static void
mpo_segment_result(int seg, const char *name, HRESULT hr)
{
   if (SUCCEEDED(hr)) {
      step_ok();
   } else {
      char msg[96];
      snprintf(msg, sizeof(msg), "segment %d (%s) Present failed, hr=0x%08lx (early stop)", seg, name,
               (unsigned long)hr);
      step_fail(msg);
   }
}

/* -mpo：指定显示器正中的无边框窗口 + 翻页模型交换链 + 移动段与静止段。
 * 窗口出现时就是深灰（同一深灰背景刷 + win_show_dark 的 cloak），符合 P0 防闪烁规则。 */
static void
run_mpo(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   HWND hwnd = NULL;
   IDXGISwapChain *sc = NULL;
   IDXGISwapChain1 *sc1 = NULL;
   IDXGISwapChainMedia *media = NULL;
   ID3D11Texture2D *bb = NULL, *block = NULL;
   ID3D11RenderTargetView *bb_rtv = NULL, *block_rtv = NULL;
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   IDXGIFactory2 *fac2 = NULL;
   HBRUSH brush = NULL;
   mpo_monitor_list mons;
   mpo_modes modes;
   HRESULT seg_hr[2] = { S_OK, S_OK };
   uint32_t nseg[2] = { 0u, 0u };
   uint32_t w = 0u, h = 0u, sw = 0u, sh = 0u, bs = MPO_BLOCK_MAX;
   uint32_t outputs = 0u;
   LONG mx = 0, my = 0, mon_w = 0, mon_h = 0;
   int mon_idx = -1;
   int frames_ok = 0, swap_ok = 0;
   HRESULT hr = S_OK;
   const char *what = "";

   memset(&mons, 0, sizeof(mons));
   memset(&modes, 0, sizeof(modes));

   /* 建窗口之前设 DPI 感知：否则缩放不是 100% 时显示器矩形是逻辑尺寸，DWM 再把窗口放大 */
   {
      DWORD gle = 0;
      const int lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 2) {
         printf("    mpo dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)\n");
      } else if (lvl == 1) {
         printf("    mpo dpi system aware (SetProcessDPIAware fallback)\n");
      } else {
         printf("    mpo dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }

   /* 显示器列表与目标显示器：-display N 从 1 起，缺省主显示器 */
   step_begin("mpo: monitor selection");
   EnumDisplayMonitors(NULL, NULL, mpo_monitor_cb, (LPARAM)&mons);
   for (unsigned i = 0; i < mons.n; i++) {
      printf("\n    mpo monitor[%u] %ldx%ld at (%ld,%ld) primary=%d", i + 1,
             (long)(mons.m[i].rc.right - mons.m[i].rc.left),
             (long)(mons.m[i].rc.bottom - mons.m[i].rc.top), (long)mons.m[i].rc.left, (long)mons.m[i].rc.top,
             mons.m[i].primary);
   }
   if (mons.n == 0u) {
      step_fail("EnumDisplayMonitors found no monitor");
      goto out;
   }
   if (g_mpo_display >= 1) {
      if ((unsigned)g_mpo_display > mons.n) {
         char msg[128];
         snprintf(msg, sizeof(msg), "-display %d out of range: %u monitor(s) found", g_mpo_display, mons.n);
         step_fail(msg);
         goto out;
      }
      mon_idx = g_mpo_display - 1;
   } else {
      for (unsigned i = 0; i < mons.n; i++) {
         if (mons.m[i].primary) {
            mon_idx = (int)i;
            break;
         }
      }
      if (mon_idx < 0) {
         mon_idx = 0; /* 没有主屏标记时用第 1 个 */
      }
   }
   mon_w = mons.m[mon_idx].rc.right - mons.m[mon_idx].rc.left;
   mon_h = mons.m[mon_idx].rc.bottom - mons.m[mon_idx].rc.top;
   w = g_mpo_w;
   h = g_mpo_h;
   if (w > (uint32_t)mon_w) {
      w = (uint32_t)mon_w; /* 请求比显示器大时压到显示器大小 */
   }
   if (h > (uint32_t)mon_h) {
      h = (uint32_t)mon_h;
   }
   if (w == 0u || h == 0u) {
      step_fail("selected monitor reports an empty rectangle");
      goto out;
   }
   mx = mons.m[mon_idx].rc.left + (mon_w - (LONG)w) / 2;
   my = mons.m[mon_idx].rc.top + (mon_h - (LONG)h) / 2;
   sw = g_mpo_scaled ? w / 2u : w; /* -scaled：交换链取窗口的一半大小，由 DWM 拉伸到窗口 */
   sh = g_mpo_scaled ? h / 2u : h;
   if (sw == 0u) {
      sw = 1u;
   }
   if (sh == 0u) {
      sh = 1u;
   }
   /* -scaled 时缓冲仅有窗口的一半，方块边长也要减半：拉伸到屏上仍是约 48x48，
    * 不超过防闪烁规则对标记的 64 像素上限（P0 安全规则，见 docs/testing/display-safety.md） */
   if (g_mpo_scaled) {
      bs = MPO_BLOCK_MAX / 2u;
   }
   if (bs > sw) {
      bs = sw;
   }
   if (bs > sh) {
      bs = sh;
   }
   printf("\n    mpo window %ux%u at (%ld,%ld) on monitor[%d] swapchain %ux%u", w, h, (long)mx, (long)my,
          mon_idx + 1, sw, sh);
   step_ok();

   /* 设备 → 适配器 → 工厂（-dflip 同款）；输出能力先逐个打一行 */
   step_begin("mpo: adapter outputs and factory");
   what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      outputs = mpo_print_outputs(ad, dev);
   }
   if (outputs == 0u) {
      printf("\n    mpo outputs 0 (adapter has no outputs; IDXGIOutput2::SupportsOverlays=n/a "
             "IDXGIOutput3::CheckOverlaySupport=n/a)");
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (SUCCEEDED(hr) && fac != NULL) {
      what = "QueryInterface(IDXGIFactory2)";
      hr = fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory2, (void **)&fac2);
   }
   if (FAILED(hr) || fac2 == NULL) {
      step_fail("device adapter / IDXGIFactory2 unavailable");
      goto out;
   }
   step_ok();

   /* 目标显示器正中的无边框窗口；窗口类背景刷与首帧底色同色（深灰 26,26,31） */
   step_begin("mpo: borderless window");
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      brush = CreateSolidBrush(RGB(26, 26, 31));
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = brush;
      wc.lpszClassName = "d3d11probe-mpo";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-mpo", "d3d11probe -mpo", WS_POPUP, mx, my, (int)w, (int)h,
                             NULL, NULL, hi, NULL);
      if (hwnd == NULL) {
         const DWORD gle = GetLastError();
         char msg[96];
         snprintf(msg, sizeof(msg), "CreateWindowEx failed, gle=%lu", (unsigned long)gle);
         step_fail(msg);
         goto out;
      }
      dc_no_round_corners(hwnd); /* Windows 11 不切圆角，四角不留桌面 */
      step_ok();
   }

   /* 翻页模型交换链：3 缓冲、B8G8R8A8_UNORM、单采样、窗口化，尺寸等于窗口客户区（-scaled 时为一半） */
   step_begin("mpo: flip-model swapchain");
   {
      DXGI_SWAP_CHAIN_DESC1 sd;
      memset(&sd, 0, sizeof(sd));
      sd.Width = sw;
      sd.Height = sh;
      sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      sd.SampleDesc.Count = 1;
      sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      sd.BufferCount = 3;
      sd.Scaling = DXGI_SCALING_STRETCH; /* hwnd 交换链用 STRETCH；-scaled 只改缓冲尺寸，由 DWM 拉伸 */
      sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
      sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      what = "CreateSwapChainForHwnd (FLIP_DISCARD, 3 buffers)";
      hr = fac2->lpVtbl->CreateSwapChainForHwnd(fac2, (IUnknown *)dev, hwnd, &sd, NULL, NULL, &sc1);
      if (SUCCEEDED(hr) && sc1 != NULL) {
         sc = (IDXGISwapChain *)sc1; /* IDXGISwapChain1 的 vtable 以 IDXGISwapChain 开头 */
      }
   }
   if (SUCCEEDED(hr) && sc != NULL) {
      what = "GetBuffer(0)";
      hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
   }
   if (SUCCEEDED(hr) && bb != NULL) {
      what = "CreateRenderTargetView (back buffer)";
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &bb_rtv);
   }
   if (SUCCEEDED(hr)) {
      D3D11_TEXTURE2D_DESC td;
      const float bc[4] = { MPO_BLOCK_R, MPO_BLOCK_G, MPO_BLOCK_B, 1.0f };
      memset(&td, 0, sizeof(td));
      td.Width = bs;
      td.Height = bs;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (block)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &block);
      if (SUCCEEDED(hr) && block != NULL) {
         what = "CreateRenderTargetView (block)";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)block, NULL, &block_rtv);
      }
      if (SUCCEEDED(hr) && block_rtv != NULL) {
         ctx->lpVtbl->ClearRenderTargetView(ctx, block_rtv, bc); /* 方块整块同一颜色，只清一次 */
      }
   }
   if (FAILED(hr) || sc == NULL || bb_rtv == NULL || block_rtv == NULL) {
      step_fail("swapchain / back buffer / block texture setup failed");
      goto out;
   }
   swap_ok = 1;

   /* 叠加模式的采样接口：取不到不判失败，每秒采样都记 n/a 并打一次原因 */
   {
      const HRESULT mhr = sc->lpVtbl->QueryInterface(sc, &IID_IDXGISwapChainMedia, (void **)&media);
      if (FAILED(mhr)) {
         media = NULL;
         printf("\n    mpo media IDXGISwapChainMedia unavailable, hr=0x%08lx; CompositionMode counting n/a",
                (unsigned long)mhr);
      }
   }
   printf("\n    mpo swapchain %ux%u buffers=3 format=B8G8R8A8_UNORM sample=1 flip=FLIP_DISCARD windowed=1 scaling=STRETCH buffer=%s",
          sw, sh, g_mpo_scaled ? "half-window" : "window");
   printf("\n    mpo picture  background=0.10,0.10,0.12 block=%ux%u screen=%ux%u color=0.00,0.80,0.70 speed=%.0f px/s still=center",
          bs, bs, g_mpo_scaled ? bs * 2u : bs, g_mpo_scaled ? bs * 2u : bs, MPO_SPEED_PX_S);
   printf("\n");
   step_ok();

   /* 窗口出现时就是深灰（类背景刷 + cloak + DwmFlush），从这一刻起算显示时间 */
   win_show_dark(hwnd);
   win_pump();

   step_begin("mpo: moving segment");
   seg_hr[0] = mpo_segment(sc, media, ctx, (ID3D11Resource *)bb, bb_rtv, (ID3D11Resource *)block, sw, sh, bs, 0.0,
                           g_mpo_seconds * 1000u, 0, &nseg[0], &modes);
   mpo_segment_result(1, "moving", seg_hr[0]);

   step_begin("mpo: still segment");
   seg_hr[1] = mpo_segment(sc, media, ctx, (ID3D11Resource *)bb, bb_rtv, (ID3D11Resource *)block, sw, sh, bs, 0.0,
                           g_mpo_hold * 1000u, 1, &nseg[1], &modes);
   mpo_segment_result(2, "still", seg_hr[1]);

   frames_ok = swap_ok && SUCCEEDED(seg_hr[0]) && SUCCEEDED(seg_hr[1]) && nseg[0] >= 1u && nseg[1] >= 1u;

out:
   printf("\n    mpo frames moving=%u still=%u\n", nseg[0], nseg[1]);
   printf("    mpo mode composed=%u overlay=%u none=%u failure=%u n/a=%u\n", modes.composed, modes.overlay, modes.none,
          modes.failure, modes.na);
   if (!swap_ok && what[0] != '\0') {
      printf("    %s failed, hr=0x%08lx\n", what, (unsigned long)hr);
   }
   if (hwnd != NULL) {
      win_retire(hwnd); /* 至少显示 1 秒，先隐藏再释放交换链：窗口不退回白底 */
   }
   if (block_rtv != NULL) {
      block_rtv->lpVtbl->Release(block_rtv);
   }
   if (block != NULL) {
      block->lpVtbl->Release(block);
   }
   if (bb_rtv != NULL) {
      bb_rtv->lpVtbl->Release(bb_rtv);
   }
   if (bb != NULL) {
      bb->lpVtbl->Release(bb);
   }
   if (media != NULL) {
      media->lpVtbl->Release(media);
   }
   if (sc != NULL) {
      sc->lpVtbl->Release(sc);
   }
   if (fac2 != NULL) {
      fac2->lpVtbl->Release(fac2);
   }
   if (fac != NULL) {
      fac->lpVtbl->Release(fac);
   }
   if (ad != NULL) {
      ad->lpVtbl->Release(ad);
   }
   if (dxdev != NULL) {
      dxdev->lpVtbl->Release(dxdev);
   }
   if (hwnd != NULL) {
      DestroyWindow(hwnd);
      win_pump();
   }
   if (brush != NULL) {
      DeleteObject(brush); /* 窗口都已销毁；类留到进程退出 */
   }
   count(frames_ok, "mpo");
}

/* ---- -mpoyuv：YUV 合成交换链的屏上探针 ----------------------------------------------------------------
 * 在指定显示器正中开一个无边框窗口，经 DirectComposition 的 surface handle 建一条 YUV 合成交换链
 * （NV12 或 YUY2、DXGI_SWAP_CHAIN_FLAG_YUV_VIDEO、FLIP_SEQUENTIAL、2 缓冲），让 dwm 有机会把它提成
 * YUV 叠加平面。先逐个输出记 IDXGIOutput3::CheckOverlaySupport 与 IDXGIOutput4::CheckOverlayColorSpaceSupport
 * 的回答，再记交换链的颜色空间与 SetColorSpace1 的返回值；每秒采一次 CompositionMode，只记录。
 * 帧内容：NV12 由视频处理器把 BGRA 画面（输入 RGB 全幅）转到交换链缓冲，输出颜色空间取 -cs；YUY2 由 CPU
 * 按 -cs 的矩阵把两种颜色换成 YCbCr 写进暂存纹理，再拷进交换链缓冲，没有矩阵的颜色空间该项 SKIP。
 * 画面仅有固定深灰底与一个 48x48 青绿方块（平移后停在正中），不做整屏换色、不闪烁（P0 防闪烁规则）。
 * 判据：交换链建成、两段各至少 1 帧、Present 不失败。合成交换链建不成、或设备没有可用的视频处理器时
 * 该项 SKIP 并写出返回码与失败的调用，因为这条链路在本机无从检验（WARP、非交互会话、驱动不收
 * YUV 合成交换链）。 */

#define MPOYUV_CS_MAX 24 /* DXGI_COLOR_SPACE_TYPE 的 0～24；0xFFFFFFFF（CUSTOM）不在 -cs 的范围内 */

typedef struct {
   uint8_t y, cb, cr;
} mpoyuv_ycc;

typedef struct {
   uint32_t cs;
   const char *matrix;
   mpoyuv_ycc bg;
   mpoyuv_ycc block;
} mpoyuv_matrix;

/* 三种矩阵下两种颜色在 YCbCr 的取值（底色 RGB 26,26,31、方块 RGB 0,204,179），由 BT.709 限幅、
 * BT.601 限幅、BT.601 全幅的换算得出。只给 YUY2 的 CPU 打包路用；其余颜色空间走视频处理器。 */
static const mpoyuv_matrix mpoyuv_matrices[] = {
   { 6u, "bt601l", { 39u, 130u, 128u }, { 136u, 147u, 40u } },
   { 7u, "bt601f", { 27u, 130u, 128u }, { 140u, 150u, 28u } },
   { 8u, "bt709l", { 39u, 130u, 128u }, { 152u, 138u, 39u } },
};

static const mpoyuv_matrix *
mpoyuv_matrix_for(uint32_t cs)
{
   for (unsigned i = 0; i < sizeof(mpoyuv_matrices) / sizeof(mpoyuv_matrices[0]); i++) {
      if (mpoyuv_matrices[i].cs == cs) {
         return &mpoyuv_matrices[i];
      }
   }
   return NULL;
}

/* 逐个输出一行 YUV 能力：CheckOverlaySupport(格式) 与 CheckOverlayColorSpaceSupport(格式, 颜色空间)。
 * 这是记录，不判失败；取不到的接口打 n/a。返回枚举到的输出个数。tag 是行首的模块名（-mpoyuv 用
 * "mpoyuv"，-dswap 用 "overlay_support"）。 */
static unsigned
mpoyuv_print_outputs(const char *tag, IDXGIAdapter *ad, ID3D11Device *dev, DXGI_FORMAT fmt, const char *fmt_name,
                     uint32_t cs)
{
   unsigned n = 0;
   if (ad == NULL) {
      return 0u;
   }
   for (UINT i = 0; i < MPO_MAX_OUTPUTS; i++) {
      IDXGIOutput *out = NULL;
      IDXGIOutput3 *o3 = NULL;
      IDXGIOutput4 *o4 = NULL;
      DXGI_OUTPUT_DESC od;
      HRESULT chr = E_NOINTERFACE;
      HRESULT cshr = E_NOINTERFACE;
      UINT flags = 0u;
      UINT csflags = 0u;
      char name[64] = "?";

      if (FAILED(ad->lpVtbl->EnumOutputs(ad, i, &out)) || out == NULL) {
         break;
      }
      memset(&od, 0, sizeof(od));
      out->lpVtbl->GetDesc(out, &od);
      wdesc_to_utf8(od.DeviceName, name, sizeof(name));
      if (SUCCEEDED(out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput3, (void **)&o3)) && o3 != NULL) {
         chr = o3->lpVtbl->CheckOverlaySupport(o3, fmt, (IUnknown *)dev, &flags);
      }
      if (SUCCEEDED(out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput4, (void **)&o4)) && o4 != NULL) {
         cshr = o4->lpVtbl->CheckOverlayColorSpaceSupport(o4, fmt, (DXGI_COLOR_SPACE_TYPE)cs, (IUnknown *)dev, &csflags);
      }
      printf("\n    %s output[%u] \"%s\" %ldx%ld at (%ld,%ld)", tag, n, name,
             (long)(od.DesktopCoordinates.right - od.DesktopCoordinates.left),
             (long)(od.DesktopCoordinates.bottom - od.DesktopCoordinates.top), (long)od.DesktopCoordinates.left,
             (long)od.DesktopCoordinates.top);
      if (o3 == NULL) {
         printf(" CheckOverlaySupport(%s)=n/a", fmt_name);
      } else if (FAILED(chr)) {
         printf(" CheckOverlaySupport(%s)=0x%08lx flags=n/a", fmt_name, (unsigned long)chr);
      } else {
         printf(" CheckOverlaySupport(%s)=0x%08lx flags=0x%x", fmt_name, (unsigned long)chr, flags);
      }
      if (o4 == NULL) {
         printf(" CheckOverlayColorSpaceSupport(%s, %u)=n/a", fmt_name, cs);
      } else if (FAILED(cshr)) {
         printf(" CheckOverlayColorSpaceSupport(%s, %u)=0x%08lx flags=n/a", fmt_name, cs, (unsigned long)cshr);
      } else {
         printf(" CheckOverlayColorSpaceSupport(%s, %u)=0x%08lx flags=0x%x", fmt_name, cs, (unsigned long)cshr,
                csflags);
      }
      if (o4 != NULL) {
         o4->lpVtbl->Release(o4);
      }
      if (o3 != NULL) {
         o3->lpVtbl->Release(o3);
      }
      out->lpVtbl->Release(out);
      n++;
   }
   return n;
}

/* YUY2 的打包：每 4 字节一组 Y0 U Y1 V，色度在水平方向 2:1 共用。方块边缘的一对里只要有一个像素
 * 在方块内，这一对就用方块的色度；亮度逐像素取。返回 Map 的 HRESULT。 */
static HRESULT
mpoyuv_fill_yuy2(ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const mpoyuv_matrix *m, uint32_t w, uint32_t h,
                 int bx, int by, uint32_t bs)
{
   D3D11_MAPPED_SUBRESOURCE mp;
   HRESULT hr;

   memset(&mp, 0, sizeof(mp));
   hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)tex, 0, D3D11_MAP_WRITE, 0, &mp);
   if (FAILED(hr)) {
      return hr;
   }
   if (mp.pData == NULL) {
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)tex, 0);
      return E_FAIL;
   }
   for (uint32_t y = 0; y < h; y++) {
      uint8_t *row = (uint8_t *)mp.pData + (size_t)y * mp.RowPitch;
      const int in_row = (int)y >= by && (int)y < by + (int)bs;
      for (uint32_t x = 0; x + 1u < w; x += 2u) {
         const int in0 = in_row && (int)x >= bx && (int)x < bx + (int)bs;
         const int in1 = in_row && (int)(x + 1u) >= bx && (int)(x + 1u) < bx + (int)bs;
         const mpoyuv_ycc *c = (in0 || in1) ? &m->block : &m->bg;
         row[x * 2u + 0u] = in0 ? m->block.y : m->bg.y;
         row[x * 2u + 1u] = c->cb;
         row[x * 2u + 2u] = in1 ? m->block.y : m->bg.y;
         row[x * 2u + 3u] = c->cr;
      }
   }
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)tex, 0);
   return S_OK;
}

/* 一帧要用的对象与尺寸。packed = 1 走 CPU 打包的 YUY2，0 走视频处理器的 NV12。 */
typedef struct {
   int packed;
   const mpoyuv_matrix *mat;
   ID3D11Texture2D *bb;
   ID3D11Texture2D *bgra;
   ID3D11RenderTargetView *bgra_rtv;
   ID3D11Texture2D *block;
   ID3D11Texture2D *yuy2;
   ID3D11VideoContext *vctx;
   ID3D11VideoProcessor *vp;
   ID3D11VideoProcessorInputView *vin;
   ID3D11VideoProcessorOutputView *vout;
   uint32_t w, h, bs;
} mpoyuv_draw;

/* 一段的帧循环：每帧把方块放到 (x, y)，交一帧，睡 16 ms；still = 1 时停在正中。
 * 每次 Blt 都重设视频处理器状态（颜色空间与矩形不靠默认值）。失败时 *what 给出出错的调用。 */
static HRESULT
mpoyuv_segment(IDXGISwapChain *sc, IDXGISwapChainMedia *media, ID3D11DeviceContext *ctx, const mpoyuv_draw *d,
               double t_base_ms, uint32_t dur_ms, int still, uint32_t *frames, mpo_modes *modes, const char **what)
{
   const float bg[4] = { MPO_BG_R, MPO_BG_G, MPO_BG_B, 1.0f };
   const uint32_t range = d->w > d->bs ? d->w - d->bs : 0u;
   const uint32_t still_x = (d->w - d->bs) / 2u;
   const uint32_t still_y = (d->h - d->bs) / 2u;
   LARGE_INTEGER t0;
   HRESULT hr = S_OK;
   uint32_t n = 0;
   uint32_t next_sample = 1000u;

   QueryPerformanceCounter(&t0);
   for (;;) {
      LARGE_INTEGER now;
      QueryPerformanceCounter(&now);
      const double el = (double)(now.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
      const int bx = (int)(still ? still_x : mpo_block_x(range, t_base_ms + el));
      const int by = (int)(still ? still_y : (d->h - d->bs) / 2u);

      /* 采样放在 Present 之前：段末那一帧也能带上一次采样 */
      if (el >= (double)next_sample) {
         mpo_sample_mode("mpo", media, modes);
         next_sample += 1000u;
      }
      if (d->packed) {
         *what = "Map/CopySubresourceRegion (YUY2 staging)";
         hr = mpoyuv_fill_yuy2(ctx, d->yuy2, d->mat, d->w, d->h, bx, by, d->bs);
         if (SUCCEEDED(hr)) {
            ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)d->bb, 0, 0, 0, 0, (ID3D11Resource *)d->yuy2, 0,
                                               NULL);
         }
      } else {
         D3D11_VIDEO_PROCESSOR_STREAM st;
         *what = "VideoProcessorBlt";
         ctx->lpVtbl->ClearRenderTargetView(ctx, d->bgra_rtv, bg);
         ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)d->bgra, 0, (UINT)bx, (UINT)by, 0,
                                            (ID3D11Resource *)d->block, 0, NULL);
         memset(&st, 0, sizeof(st));
         st.Enable = TRUE;
         st.OutputIndex = 0;
         st.pInputSurface = d->vin;
         hr = d->vctx->lpVtbl->VideoProcessorBlt(d->vctx, d->vp, d->vout, 0, 1, &st);
      }
      if (FAILED(hr)) {
         break;
      }
      *what = "Present";
      hr = sc->lpVtbl->Present(sc, 1, 0);
      n++;
      win_pump();
      Sleep(16);
      if (FAILED(hr) || (el >= (double)dur_ms && n >= 1u)) {
         break;
      }
   }
   *frames = n;
   return hr;
}

/* -mpoyuv：指定显示器上的 YUV 合成交换链 + 移动段与静止段。窗口出现时就是深灰（同一深灰背景刷 +
 * win_show_dark 的 cloak），符合 P0 防闪烁规则。 */
static void
run_mpoyuv(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   const DXGI_FORMAT fmt = g_mpoyuv_yuy2 ? DXGI_FORMAT_YUY2 : DXGI_FORMAT_NV12;
   const char *fmt_name = g_mpoyuv_yuy2 ? "YUY2" : "NV12";
   HWND hwnd = NULL;
   IDXGISwapChain1 *sc1 = NULL;
   IDXGISwapChain *sc = NULL;
   IDXGISwapChainMedia *media = NULL;
   ID3D11Texture2D *bb = NULL;
   ID3D11Texture2D *bgra = NULL, *block = NULL, *yuy2_stg = NULL;
   ID3D11RenderTargetView *bgra_rtv = NULL, *block_rtv = NULL;
   ID3D11VideoDevice *vdev = NULL;
   ID3D11VideoContext *vctx = NULL;
   ID3D11VideoContext1 *vctx1 = NULL;
   ID3D11VideoProcessorEnumerator *vpen = NULL;
   ID3D11VideoProcessor *vp = NULL;
   ID3D11VideoProcessorInputView *vin = NULL;
   ID3D11VideoProcessorOutputView *vout = NULL;
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   IDXGIFactoryMedia *fmedia = NULL;
   pdc_device *dcd = NULL;
   pdc_target *dct = NULL;
   pdc_visual *dcv = NULL;
   IUnknown *dcsurf = NULL;
   HANDLE surf = NULL;
   HMODULE dcm = NULL;
   PFN_PDC_CREATEDEVICE dc_create = NULL;
   PFN_PDC_CREATESURFACEHANDLE dc_surf = NULL;
   HBRUSH brush = NULL;
   mpo_monitor_list mons;
   mpo_modes modes;
   mpoyuv_draw draw;
   const mpoyuv_matrix *mat = NULL;
   /* -scaled 的 2 倍缩放矩阵：m11 = m22 = 2，其余 0（D2D_MATRIX_3X2_F 的 m11 m12 m21 m22 dx dy） */
   const pdc_matrix_3x2 scale2 = { 2.0f, 0.0f, 0.0f, 2.0f, 0.0f, 0.0f };
   uint32_t w = 0u, h = 0u, sw = 0u, sh = 0u, bs = MPO_BLOCK_MAX, outputs = 0u;
   uint32_t nseg[2] = { 0u, 0u };
   LONG mx = 0, my = 0, mon_w = 0, mon_h = 0;
   int mon_idx = -1;
   int swap_ok = 0, frames_ok = 0, skip = 0;
   HRESULT seg_hr[2] = { S_OK, S_OK };
   HRESULT cs_hr = E_NOINTERFACE;
   HRESULT hr = S_OK;
   HRESULT skip_hr = S_OK;
   const char *skip_reason = "";
   const char *what = "";
   const char *seg_what[2] = { "", "" };
   const char *vp_iface = "none";

   memset(&mons, 0, sizeof(mons));
   memset(&modes, 0, sizeof(modes));
   memset(&draw, 0, sizeof(draw));

   /* YUY2 一支仅有 BT.601 限幅、BT.601 全幅、BT.709 限幅三个矩阵；其余颜色空间无从打包，该项 SKIP */
   mat = mpoyuv_matrix_for(g_mpoyuv_cs);
   if (g_mpoyuv_yuy2 && mat == NULL) {
      printf("\n    mpoyuv yuy2 needs a cpu matrix; color space %u has none (bt601l, bt601f, bt709l only)\n",
             g_mpoyuv_cs);
      printf("TEST %-14s SKIP reason=the yuy2 staging path has no matrix for color space %u\n", "mpoyuv",
             g_mpoyuv_cs);
      return;
   }

   /* 建窗口之前设 DPI 感知：否则缩放不是 100% 时显示器矩形是逻辑尺寸，DWM 再把窗口放大 */
   {
      DWORD gle = 0;
      const int lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 2) {
         printf("    mpoyuv dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)\n");
      } else if (lvl == 1) {
         printf("    mpoyuv dpi system aware (SetProcessDPIAware fallback)\n");
      } else {
         printf("    mpoyuv dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }

   /* 显示器列表与目标显示器：与 -mpo 同一套选择（-display N 从 1 起，缺省主显示器） */
   step_begin("mpoyuv: monitor selection");
   EnumDisplayMonitors(NULL, NULL, mpo_monitor_cb, (LPARAM)&mons);
   for (unsigned i = 0; i < mons.n; i++) {
      printf("\n    mpoyuv monitor[%u] %ldx%ld at (%ld,%ld) primary=%d", i + 1,
             (long)(mons.m[i].rc.right - mons.m[i].rc.left),
             (long)(mons.m[i].rc.bottom - mons.m[i].rc.top), (long)mons.m[i].rc.left, (long)mons.m[i].rc.top,
             mons.m[i].primary);
   }
   if (mons.n == 0u) {
      step_fail("EnumDisplayMonitors found no monitor");
      goto out;
   }
   if (g_mpo_display >= 1) {
      if ((unsigned)g_mpo_display > mons.n) {
         char msg[128];
         snprintf(msg, sizeof(msg), "-display %d out of range: %u monitor(s) found", g_mpo_display, mons.n);
         step_fail(msg);
         goto out;
      }
      mon_idx = g_mpo_display - 1;
   } else {
      for (unsigned i = 0; i < mons.n; i++) {
         if (mons.m[i].primary) {
            mon_idx = (int)i;
            break;
         }
      }
      if (mon_idx < 0) {
         mon_idx = 0; /* 没有主屏标记时用第 1 个 */
      }
   }
   mon_w = mons.m[mon_idx].rc.right - mons.m[mon_idx].rc.left;
   mon_h = mons.m[mon_idx].rc.bottom - mons.m[mon_idx].rc.top;
   w = g_mpo_w;
   h = g_mpo_h;
   if (w > (uint32_t)mon_w) {
      w = (uint32_t)mon_w;
   }
   if (h > (uint32_t)mon_h) {
      h = (uint32_t)mon_h;
   }
   /* YUV 4:2:0 与 4:2:2 的缓冲宽高取偶数（与内核的取整规则同一口径） */
   w &= ~1u;
   h &= ~1u;
   /* -scaled：交换链取窗口的一半，再向下取整为偶数，由 visual 的 2 倍缩放变换拉伸到整个窗口。
    * 方块边长不减半：交换链里仍是 48x48（防闪烁规则按交换链尺寸判），屏上显示约 96x96。 */
   sw = g_mpo_scaled ? ((w / 2u) & ~1u) : w;
   sh = g_mpo_scaled ? ((h / 2u) & ~1u) : h;
   if (sw < 16u || sh < 16u) {
      step_fail("selected window is too small for a yuv swap chain");
      goto out;
   }
   mx = mons.m[mon_idx].rc.left + (mon_w - (LONG)w) / 2;
   my = mons.m[mon_idx].rc.top + (mon_h - (LONG)h) / 2;
   if (bs > sw) {
      bs = sw;
   }
   if (bs > sh) {
      bs = sh;
   }
   printf("\n    mpoyuv window %ux%u at (%ld,%ld) on monitor[%d] swapchain %ux%u%s", w, h, (long)mx, (long)my,
          mon_idx + 1, sw, sh, g_mpo_scaled ? " scaled=1" : "");
   step_ok();

   /* 目标显示器正中的无边框窗口；窗口类背景刷与首帧底色同色（深灰 26,26,31） */
   step_begin("mpoyuv: borderless window");
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      brush = CreateSolidBrush(RGB(26, 26, 31));
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = brush;
      wc.lpszClassName = "d3d11probe-mpoyuv";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-mpoyuv", "d3d11probe -mpoyuv", WS_POPUP, mx, my, (int)w,
                             (int)h, NULL, NULL, hi, NULL);
      if (hwnd == NULL) {
         const DWORD gle = GetLastError();
         char msg[96];
         snprintf(msg, sizeof(msg), "CreateWindowEx failed, gle=%lu", (unsigned long)gle);
         step_fail(msg);
         goto out;
      }
      dc_no_round_corners(hwnd); /* Windows 11 不切圆角，四角不留桌面 */
      step_ok();
   }

   /* 设备 → 适配器 → 工厂 → IDXGIFactoryMedia；输出能力先逐个打一行 */
   step_begin("mpoyuv: composition surface and swapchain");
   what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      outputs = mpoyuv_print_outputs("mpoyuv", ad, dev, fmt, fmt_name, g_mpoyuv_cs);
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (SUCCEEDED(hr) && fac != NULL) {
      what = "QueryInterface(IDXGIFactoryMedia)";
      hr = fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactoryMedia, (void **)&fmedia);
   }
   if (outputs == 0u) {
      printf("\n    mpoyuv outputs 0 (adapter has no outputs; CheckOverlaySupport=n/a "
             "CheckOverlayColorSpaceSupport=n/a)");
   }
   /* dcomp.dll 动态取：surface handle 与 DComp 设备都用它的导出（导入表白名单里没有它） */
   if (SUCCEEDED(hr)) {
      what = "LoadLibrary(dcomp.dll)";
      dcm = LoadLibraryA("dcomp.dll");
      if (dcm == NULL) {
         hr = HRESULT_FROM_WIN32(GetLastError());
      }
   }
   if (SUCCEEDED(hr)) {
      what = "GetProcAddress(DCompositionCreateSurfaceHandle / DCompositionCreateDevice)";
      dc_surf = (PFN_PDC_CREATESURFACEHANDLE)(void *)(uintptr_t)GetProcAddress(dcm, "DCompositionCreateSurfaceHandle");
      dc_create = (PFN_PDC_CREATEDEVICE)(void *)(uintptr_t)GetProcAddress(dcm, "DCompositionCreateDevice");
      if (dc_surf == NULL || dc_create == NULL) {
         hr = HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
      }
   }
   if (SUCCEEDED(hr)) {
      what = "DCompositionCreateSurfaceHandle";
      hr = dc_surf((DWORD)GENERIC_ALL, NULL, &surf);
   }
   if (SUCCEEDED(hr) && fmedia != NULL && surf != NULL) {
      DXGI_SWAP_CHAIN_DESC1 sd;
      memset(&sd, 0, sizeof(sd));
      sd.Width = sw;
      sd.Height = sh;
      sd.Format = fmt;
      sd.SampleDesc.Count = 1;
      sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      sd.BufferCount = 2;
      sd.Scaling = DXGI_SCALING_STRETCH; /* 合成交换链只收 STRETCH */
      sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
      sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      sd.Flags = DXGI_SWAP_CHAIN_FLAG_YUV_VIDEO;
      what = "CreateSwapChainForCompositionSurfaceHandle";
      hr = fmedia->lpVtbl->CreateSwapChainForCompositionSurfaceHandle(fmedia, (IUnknown *)dev, surf, &sd, NULL, &sc1);
   }
   if (FAILED(hr) || sc1 == NULL) {
      skip = 1;
      skip_hr = FAILED(hr) ? hr : E_FAIL;
      skip_reason = what;
      goto out;
   }
   sc = (IDXGISwapChain *)sc1; /* IDXGISwapChain1 的 vtable 以 IDXGISwapChain 开头 */
   step_ok();

   /* 交换链的颜色空间：只记录返回值，不进判据 */
   {
      IDXGISwapChain3 *sc3 = NULL;
      const HRESULT qi_hr = sc->lpVtbl->QueryInterface(sc, &IID_IDXGISwapChain3, (void **)&sc3);
      cs_hr = qi_hr;
      if (SUCCEEDED(qi_hr) && sc3 != NULL) {
         cs_hr = sc3->lpVtbl->SetColorSpace1(sc3, (DXGI_COLOR_SPACE_TYPE)g_mpoyuv_cs);
      }
      if (sc3 != NULL) {
         sc3->lpVtbl->Release(sc3);
      }
   }
   printf("\n    mpoyuv swapchain %ux%u buffers=2 format=%s sample=1 flip=FLIP_SEQUENTIAL yuv_video=1 "
          "colorspace=%u SetColorSpace1=0x%08lx path=%s\n",
          sw, sh, fmt_name, g_mpoyuv_cs, (unsigned long)cs_hr, g_mpoyuv_yuy2 ? "cpu-yuy2" : "video-processor");

   /* 交换链缓冲挂到 DirectComposition 的 visual 上。这一段失败说明本机没有可用的合成链路
    * （DWM 不在、会话 0、驱动不收）：SKIP 并带返回码 */
   step_begin("mpoyuv: direct composition visual");
   what = "GetBuffer(0)";
   hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
   if (FAILED(hr) || bb == NULL) {
      step_fail("swapchain buffer (ID3D11Texture2D) unavailable");
      goto out;
   }
   what = "DCompositionCreateDevice";
   hr = dc_create(dxdev, &PDC_IID_IDCompositionDevice, (void **)&dcd);
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::CreateTargetForHwnd";
      hr = dcd->lpVtbl->CreateTargetForHwnd(dcd, hwnd, TRUE, &dct);
   }
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::CreateSurfaceFromHandle";
      hr = dcd->lpVtbl->CreateSurfaceFromHandle(dcd, surf, &dcsurf);
   }
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::CreateVisual";
      hr = dcd->lpVtbl->CreateVisual(dcd, &dcv);
   }
   if (SUCCEEDED(hr) && dcv != NULL) {
      what = "IDCompositionVisual::SetContent(surface)";
      hr = dcv->lpVtbl->SetContent(dcv, dcsurf);
   }
   /* -scaled：交换链仅有窗口的一半，visual 的 2 倍缩放变换把它放大到整个窗口（dwm 按变换缩放，
    * 与 -mpo 的交换链 STRETCH 同一效果）。窗口的另外一半区域由放大后的画面盖住。 */
   if (SUCCEEDED(hr) && dcv != NULL && g_mpo_scaled) {
      what = "IDCompositionVisual::SetTransform(scale x2)";
      hr = dcv->lpVtbl->SetTransform(dcv, &scale2);
   }
   if (SUCCEEDED(hr) && dct != NULL && dcv != NULL) {
      what = "IDCompositionTarget::SetRoot";
      hr = dct->lpVtbl->SetRoot(dct, dcv);
   }
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::Commit";
      hr = dcd->lpVtbl->Commit(dcd);
   }
   if (FAILED(hr) || dcd == NULL || dct == NULL || dcv == NULL || dcsurf == NULL) {
      skip = 1;
      skip_hr = FAILED(hr) ? hr : E_FAIL;
      skip_reason = what;
      goto out;
   }
   swap_ok = 1;
   step_ok();

   /* 方块纹理：整块同一颜色，只清一次 */
   {
      D3D11_TEXTURE2D_DESC td;
      const float bc[4] = { MPO_BLOCK_R, MPO_BLOCK_G, MPO_BLOCK_B, 1.0f };
      memset(&td, 0, sizeof(td));
      td.Width = bs;
      td.Height = bs;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (block)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &block);
      if (SUCCEEDED(hr) && block != NULL) {
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)block, NULL, &block_rtv);
      }
      if (SUCCEEDED(hr) && block_rtv != NULL) {
         ctx->lpVtbl->ClearRenderTargetView(ctx, block_rtv, bc);
      }
   }
   if (FAILED(hr) || block == NULL || block_rtv == NULL) {
      char msg[160];
      snprintf(msg, sizeof(msg), "block texture setup failed: %s hr=0x%08lx", what, (unsigned long)hr);
      step_fail(msg);
      goto out;
   }

   if (g_mpoyuv_yuy2) {
      /* YUY2：暂存纹理由 CPU 写，再整块拷进交换链缓冲 */
      D3D11_TEXTURE2D_DESC td;
      step_begin("mpoyuv: yuy2 staging picture");
      memset(&td, 0, sizeof(td));
      td.Width = sw;
      td.Height = sh;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_YUY2;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_STAGING;
      td.BindFlags = 0;
      td.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
      what = "CreateTexture2D (YUY2 staging)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &yuy2_stg);
      if (FAILED(hr) || yuy2_stg == NULL) {
         char msg[160];
         snprintf(msg, sizeof(msg), "YUY2 staging texture creation failed: %s hr=0x%08lx", what, (unsigned long)hr);
         step_fail(msg);
         goto out;
      }
      step_ok();
      draw.packed = 1;
      draw.mat = mat;
      draw.yuy2 = yuy2_stg;
      printf("\n    mpoyuv ycbcr matrix=%s background=(%u,%u,%u) block=(%u,%u,%u)", mat->matrix, mat->bg.y, mat->bg.cb,
             mat->bg.cr, mat->block.y, mat->block.cb, mat->block.cr);
   } else {
      /* NV12：BGRA 画布 → 视频处理器 → 交换链缓冲 */
      D3D11_TEXTURE2D_DESC td;
      D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd;
      D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd;
      D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd;
      RECT rc;

      step_begin("mpoyuv: video processor (NV12)");
      /* BGRA 画布：D3D 资源，失败算 FAIL；尺寸与交换链相同（-scaled 时是窗口的一半） */
      memset(&td, 0, sizeof(td));
      td.Width = sw;
      td.Height = sh;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (BGRA picture)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &bgra);
      if (SUCCEEDED(hr) && bgra != NULL) {
         what = "CreateRenderTargetView (BGRA picture)";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bgra, NULL, &bgra_rtv);
      }
      if (FAILED(hr) || bgra == NULL || bgra_rtv == NULL) {
         char msg[160];
         snprintf(msg, sizeof(msg), "BGRA picture setup failed: %s hr=0x%08lx", what, (unsigned long)hr);
         step_fail(msg);
         goto out;
      }
      /* 视频处理器与两个视图：设备没有可用的视频处理器时（WARP 一类）这条链路无从检验，SKIP */
      what = "QueryInterface(ID3D11VideoDevice)";
      hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D11VideoDevice, (void **)&vdev);
      if (SUCCEEDED(hr) && vdev != NULL) {
         what = "QueryInterface(ID3D11VideoContext)";
         hr = ctx->lpVtbl->QueryInterface(ctx, &IID_ID3D11VideoContext, (void **)&vctx);
      }
      if (SUCCEEDED(hr) && vctx != NULL) {
         vctx1 = NULL;
         if (SUCCEEDED(ctx->lpVtbl->QueryInterface(ctx, &IID_ID3D11VideoContext1, (void **)&vctx1)) && vctx1 != NULL) {
            vp_iface = "ID3D11VideoContext1";
         } else {
            vctx1 = NULL;
            vp_iface = "ID3D11VideoContext";
         }
      }
      memset(&cd, 0, sizeof(cd));
      cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
      cd.InputWidth = sw;
      cd.InputHeight = sh;
      cd.OutputWidth = sw;
      cd.OutputHeight = sh;
      cd.InputFrameRate.Numerator = 30;
      cd.InputFrameRate.Denominator = 1;
      cd.OutputFrameRate.Numerator = 30;
      cd.OutputFrameRate.Denominator = 1;
      cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
      what = "CreateVideoProcessorEnumerator";
      if (SUCCEEDED(hr) && vdev != NULL) {
         what = "CreateVideoProcessorEnumerator";
         hr = vdev->lpVtbl->CreateVideoProcessorEnumerator(vdev, &cd, &vpen);
      }
      if (SUCCEEDED(hr) && vpen != NULL) {
         what = "CreateVideoProcessor";
         hr = vdev->lpVtbl->CreateVideoProcessor(vdev, vpen, 0, &vp);
      }
      memset(&ivd, 0, sizeof(ivd));
      ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
      if (SUCCEEDED(hr) && vpen != NULL) {
         what = "CreateVideoProcessorInputView";
         hr = vdev->lpVtbl->CreateVideoProcessorInputView(vdev, (ID3D11Resource *)bgra, vpen, &ivd, &vin);
      }
      memset(&ovd, 0, sizeof(ovd));
      ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
      if (SUCCEEDED(hr) && vpen != NULL) {
         what = "CreateVideoProcessorOutputView(swapchain)";
         hr = vdev->lpVtbl->CreateVideoProcessorOutputView(vdev, (ID3D11Resource *)bb, vpen, &ovd, &vout);
      }
      if (FAILED(hr) || vdev == NULL || vctx == NULL || vpen == NULL || vp == NULL || vin == NULL || vout == NULL) {
         skip = 1;
         skip_hr = FAILED(hr) ? hr : E_FAIL;
         skip_reason = what;
         goto out;
      }
      /* 每次 Blt 都重设状态：输入 RGB 全幅、输出取 -cs，矩形取全帧 */
      rc.left = 0;
      rc.top = 0;
      rc.right = (LONG)sw;
      rc.bottom = (LONG)sh;
      vctx->lpVtbl->VideoProcessorSetStreamFrameFormat(vctx, vp, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
      vctx->lpVtbl->VideoProcessorSetStreamSourceRect(vctx, vp, 0, TRUE, &rc);
      vctx->lpVtbl->VideoProcessorSetStreamDestRect(vctx, vp, 0, TRUE, &rc);
      vctx->lpVtbl->VideoProcessorSetOutputTargetRect(vctx, vp, TRUE, &rc);
      if (vctx1 != NULL) {
         vctx1->lpVtbl->VideoProcessorSetStreamColorSpace1(vctx1, vp, 0, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
         vctx1->lpVtbl->VideoProcessorSetOutputColorSpace1(vctx1, vp, (DXGI_COLOR_SPACE_TYPE)g_mpoyuv_cs);
      } else {
         D3D11_VIDEO_PROCESSOR_COLOR_SPACE in_cs, out_cs;
         memset(&in_cs, 0, sizeof(in_cs)); /* 全幅 RGB */
         memset(&out_cs, 0, sizeof(out_cs));
         out_cs.YCbCr_Matrix = (g_mpoyuv_cs == 6u || g_mpoyuv_cs == 7u) ? 0u : 1u; /* 0 = BT.601, 1 = BT.709 */
         out_cs.Nominal_Range = (g_mpoyuv_cs == 6u || g_mpoyuv_cs == 8u) ? 1u : 2u; /* 1 = 16..235, 2 = 0..255 */
         vctx->lpVtbl->VideoProcessorSetStreamColorSpace(vctx, vp, 0, &in_cs);
         vctx->lpVtbl->VideoProcessorSetOutputColorSpace(vctx, vp, &out_cs);
      }
      step_ok();
      printf("\n    mpoyuv video processor input=RGB_FULL_G22_NONE_P709 output=%u interface=%s", g_mpoyuv_cs,
             vp_iface);
      draw.packed = 0;
      draw.bgra = bgra;
      draw.bgra_rtv = bgra_rtv;
      draw.vctx = vctx;
      draw.vp = vp;
      draw.vin = vin;
      draw.vout = vout;
   }
   draw.bb = bb;
   draw.block = block;
   draw.w = sw;
   draw.h = sh;
   draw.bs = bs;
   printf("\n    mpoyuv picture  background=0.10,0.10,0.12 block=%ux%u color=0.00,0.80,0.70 speed=%.0f px/s "
          "still=center",
          bs, bs, MPO_SPEED_PX_S);
   printf("\n");

   /* 叠加模式的采样接口：取不到不判失败，每秒采样都记 n/a 并打一次原因 */
   {
      const HRESULT mhr = sc->lpVtbl->QueryInterface(sc, &IID_IDXGISwapChainMedia, (void **)&media);
      if (FAILED(mhr)) {
         media = NULL;
         printf("\n    mpoyuv media IDXGISwapChainMedia unavailable, hr=0x%08lx; CompositionMode counting n/a",
                (unsigned long)mhr);
      }
   }

   /* 窗口出现时就是深灰（类背景刷 + cloak + DwmFlush），从这一刻起算显示时间 */
   win_show_dark(hwnd);
   win_pump();

   step_begin("mpoyuv: moving segment");
   seg_hr[0] = mpoyuv_segment(sc, media, ctx, &draw, 0.0, g_mpo_seconds * 1000u, 0, &nseg[0], &modes, &seg_what[0]);
   if (FAILED(seg_hr[0])) {
      char msg[192];
      snprintf(msg, sizeof(msg), "segment 1 (moving) %s failed, hr=0x%08lx (early stop)", seg_what[0],
               (unsigned long)seg_hr[0]);
      step_fail(msg);
   } else {
      step_ok();
   }

   step_begin("mpoyuv: still segment");
   seg_hr[1] = mpoyuv_segment(sc, media, ctx, &draw, 0.0, g_mpo_hold * 1000u, 1, &nseg[1], &modes, &seg_what[1]);
   if (FAILED(seg_hr[1])) {
      char msg[192];
      snprintf(msg, sizeof(msg), "segment 2 (still) %s failed, hr=0x%08lx (early stop)", seg_what[1],
               (unsigned long)seg_hr[1]);
      step_fail(msg);
   } else {
      step_ok();
   }

   frames_ok = swap_ok && SUCCEEDED(seg_hr[0]) && SUCCEEDED(seg_hr[1]) && nseg[0] >= 1u && nseg[1] >= 1u;

out:
   printf("\n    mpoyuv frames moving=%u still=%u\n", nseg[0], nseg[1]);
   printf("    mpoyuv mode composed=%u overlay=%u none=%u failure=%u n/a=%u\n", modes.composed, modes.overlay,
          modes.none, modes.failure, modes.na);
   if (!swap_ok && !skip && what[0] != '\0') {
      printf("    %s failed, hr=0x%08lx\n", what, (unsigned long)hr);
   }
   if (skip) {
      printf("TEST %-14s SKIP hr=0x%08lx reason=%s\n", "mpoyuv", (unsigned long)skip_hr, skip_reason);
   } else {
      count(frames_ok, "mpoyuv");
   }
   if (hwnd != NULL) {
      win_retire(hwnd); /* 至少显示 1 秒，先隐藏再释放交换链：窗口不退回白底 */
   }
   FL_REL(dcsurf);
   FL_REL(dct);
   FL_REL(dcd);
   FL_REL(vout);
   FL_REL(vin);
   FL_REL(vp);
   FL_REL(vpen);
   FL_REL(vctx1);
   FL_REL(vctx);
   FL_REL(vdev);
   FL_REL(yuy2_stg);
   FL_REL(bgra_rtv);
   FL_REL(bgra);
   FL_REL(block_rtv);
   FL_REL(block);
   FL_REL(bb);
   FL_REL(media);
   FL_REL(sc);
   FL_REL(fmedia);
   FL_REL(fac);
   FL_REL(ad);
   FL_REL(dxdev);
   if (surf != NULL) {
      CloseHandle(surf);
   }
   if (dcm != NULL) {
      FreeLibrary(dcm);
   }
   if (hwnd != NULL) {
      DestroyWindow(hwnd);
      win_pump();
   }
   if (brush != NULL) {
      DeleteObject(brush); /* 窗口都已销毁；类留到进程退出 */
   }
}

/* ---- -dswap：DXGI 解码交换链的屏上探针 ---------------------------------------------------
 * 照浏览器的条件建解码交换链（NV12、D3D11_BIND_DECODER、不共享、数组多于 1 层）：指定显示器正中的
 * 960x540 无边框窗口，每 500 ms 用 PresentBuffer(k, 1, 0) 交数组的第 k 层，画面只差方块的位置。
 * 判据：纹理与交换链建成、每次 PresentBuffer 回 S_OK、至少交 2 × 层数次；-scaled 时另要求源矩形、
 * 目标矩形、目的表面尺寸与颜色空间四项设定都成功；合成状态只记录。 */

#define DSWAP_SLICES_MIN 2u
#define DSWAP_SLICES_MAX 8u
#define DSWAP_WIN_W 960u     /* 窗口客户区、目的表面尺寸与目标矩形的宽，与 -mpo 的缺省客户区相同 */
#define DSWAP_WIN_H 540u
#define DSWAP_PERIOD_MS 500u /* 换层间隔：标记变化不快于每 500 ms 一次（P0 防闪烁规则） */
#define DSWAP_BLOCK_MAX 48u  /* 方块边长上限（交换链像素，防闪烁规则上限 64）；-scaled 时减半 */
/* 逐行打印的交帧数（含窗口显示之前的第 0 帧）。其后的交帧只在失败时打印，结束时打一行 total= failed= 汇总，
 * -seconds 3600 时输出不超过数十行 */
#define DSWAP_PRESENT_LINES 25u

/* -dswap 的 -cs 换成 SetColorSpace 的 YCbCr 标志。6 = BT.601 限幅，7 = BT.601 全幅，8 = BT.709 限幅
 * [SDK: dxgi1_3.h 的 DXGI_MULTIPLANE_OVERLAY_YCbCr_FLAGS]。其余取值由用法检查挡掉。 */
static UINT
dswap_colorspace_flags(uint32_t cs)
{
   switch (cs) {
   case 6u:
      return DXGI_MULTIPLANE_OVERLAY_YCbCr_FLAG_NOMINAL_RANGE;
   case 7u:
      return 0u;
   default: /* 8：BT.709 限幅 */
      return DXGI_MULTIPLANE_OVERLAY_YCbCr_FLAG_NOMINAL_RANGE | DXGI_MULTIPLANE_OVERLAY_YCbCr_FLAG_BT709;
   }
}

/* -dswap：解码纹理数组 + DXGI 解码交换链 + DirectComposition visual，逐层呈现。
 * 窗口出现时就是深灰（同一深灰背景刷 + win_show_dark 的 cloak），符合 P0 防闪烁规则。 */
static void
run_dswap(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   const DXGI_FORMAT fmt = DXGI_FORMAT_NV12;
   const uint32_t slices = g_dswap_slices;
   HWND hwnd = NULL;
   IDXGIDecodeSwapChain *dsc = NULL;
   IDXGISwapChainMedia *media = NULL;
   ID3D11Texture2D *decode = NULL, *mid = NULL, *bgra = NULL, *block = NULL;
   ID3D11RenderTargetView *bgra_rtv = NULL, *block_rtv = NULL;
   ID3D11VideoDevice *vdev = NULL;
   ID3D11VideoContext *vctx = NULL;
   ID3D11VideoContext1 *vctx1 = NULL;
   ID3D11VideoProcessorEnumerator *vpen = NULL;
   ID3D11VideoProcessor *vp = NULL;
   ID3D11VideoProcessorInputView *vin = NULL;
   ID3D11VideoProcessorOutputView *vout = NULL;
   IDXGIResource *decode_res = NULL;
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   IDXGIFactoryMedia *fmedia = NULL;
   pdc_device *dcd = NULL;
   pdc_target *dct = NULL;
   pdc_visual *dcv = NULL;
   IUnknown *dcsurf = NULL;
   HANDLE surf = NULL;
   HMODULE dcm = NULL;
   PFN_PDC_CREATEDEVICE dc_create = NULL;
   PFN_PDC_CREATESURFACEHANDLE dc_surf = NULL;
   HBRUSH brush = NULL;
   mpo_monitor_list mons;
   mpo_modes modes;
   const char *vp_iface = "none";
   uint32_t w = 0u, h = 0u, tw = 0u, th = 0u, ratio = 1u, bs = DSWAP_BLOCK_MAX;
   uint32_t x0 = 64u, spacing = 192u, outputs = 0u, presents = 0u;
   LONG mx = 0, my = 0, mon_w = 0, mon_h = 0;
   const float bg[4] = { MPO_BG_R, MPO_BG_G, MPO_BG_B, 1.0f };
   int mon_idx = -1;
   int swap_ok = 0, slices_ok = 0, presents_ok = 0, skip = 0;
   int scaled_geometry_ok = 1; /* -scaled 的拉伸由 SetSourceRect / SetTargetRect / SetDestSize / SetColorSpace 决定 */
   HRESULT hr = S_OK;
   HRESULT skip_hr = S_OK;
   const char *skip_reason = "";
   const char *what = "";
   const char *fail_reason = "none";

   memset(&mons, 0, sizeof(mons));
   memset(&modes, 0, sizeof(modes));

   /* 建窗口之前设 DPI 感知：否则缩放不是 100% 时显示器矩形是逻辑尺寸，DWM 再把窗口放大 */
   {
      DWORD gle = 0;
      const int lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 2) {
         printf("    dswap dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)\n");
      } else if (lvl == 1) {
         printf("    dswap dpi system aware (SetProcessDPIAware fallback)\n");
      } else {
         printf("    dswap dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }

   /* 显示器列表与目标显示器：与 -mpo 同一套选择（-display N 从 1 起，缺省主显示器） */
   step_begin("dswap: monitor selection");
   EnumDisplayMonitors(NULL, NULL, mpo_monitor_cb, (LPARAM)&mons);
   for (unsigned i = 0; i < mons.n; i++) {
      printf("\n    dswap monitor[%u] %ldx%ld at (%ld,%ld) primary=%d", i + 1,
             (long)(mons.m[i].rc.right - mons.m[i].rc.left), (long)(mons.m[i].rc.bottom - mons.m[i].rc.top),
             (long)mons.m[i].rc.left, (long)mons.m[i].rc.top, mons.m[i].primary);
   }
   if (mons.n == 0u) {
      step_fail("EnumDisplayMonitors found no monitor");
      fail_reason = "no monitor";
      goto out;
   }
   if (g_mpo_display >= 1) {
      if ((unsigned)g_mpo_display > mons.n) {
         char msg[128];
         snprintf(msg, sizeof(msg), "-display %d out of range: %u monitor(s) found", g_mpo_display, mons.n);
         step_fail(msg);
         fail_reason = "display out of range";
         goto out;
      }
      mon_idx = g_mpo_display - 1;
   } else {
      for (unsigned i = 0; i < mons.n; i++) {
         if (mons.m[i].primary) {
            mon_idx = (int)i;
            break;
         }
      }
      if (mon_idx < 0) {
         mon_idx = 0; /* 没有主屏标记时用第 1 个 */
      }
   }
   mon_w = mons.m[mon_idx].rc.right - mons.m[mon_idx].rc.left;
   mon_h = mons.m[mon_idx].rc.bottom - mons.m[mon_idx].rc.top;
   w = DSWAP_WIN_W;
   h = DSWAP_WIN_H;
   if (w > (uint32_t)mon_w) {
      w = (uint32_t)mon_w;
   }
   if (h > (uint32_t)mon_h) {
      h = (uint32_t)mon_h;
   }
   /* -scaled：纹理取窗口的一半（NV12 的宽高取偶数），目的表面尺寸与目标矩形取整个窗口，
    * 由交换链把半尺寸的纹理拉伸到窗口 */
   tw = g_mpo_scaled ? ((w / 2u) & ~1u) : w;
   th = g_mpo_scaled ? ((h / 2u) & ~1u) : h;
   if (tw < 16u || th < 16u) {
      step_fail("selected window is too small for a decode swap chain");
      fail_reason = "window too small";
      goto out;
   }
   ratio = w / tw; /* 屏上坐标 = 纹理坐标 × ratio（-scaled 时 2） */
   if (ratio == 0u) {
      ratio = 1u;
   }
   bs = DSWAP_BLOCK_MAX / ratio;
   x0 = 64u / ratio;
   spacing = 192u / ratio;
   /* 4 层时最后一个方块止于 64 + 3×192 + 48 = 688，仍在 960 之内（-scaled 时 32 + 3×96 + 24 = 344，
    * 在 480 之内）；5 层止于 880，层距也仍是 192。6 层起超出纹理宽，按纹理宽等分收窄层距，保证每个
    * 方块整个落在纹理内，8 层时层距为 120（-scaled 时 60）。实际层距写在 dswap picture 行 */
   if (slices > 1u && x0 + (slices - 1u) * spacing + bs > tw) {
      spacing = ((tw - x0 - bs) / (slices - 1u)) & ~1u;
      if (spacing < 2u) {
         spacing = 2u;
      }
   }
   mx = mons.m[mon_idx].rc.left + (mon_w - (LONG)w) / 2;
   my = mons.m[mon_idx].rc.top + (mon_h - (LONG)h) / 2;
   printf("\n    dswap window %ux%u at (%ld,%ld) on monitor[%d] texture %ux%u%s", w, h, (long)mx, (long)my,
          mon_idx + 1, tw, th, g_mpo_scaled ? " scaled=1" : "");
   step_ok();

   /* 目标显示器正中的无边框窗口；窗口类背景刷与首帧底色同色（深灰 26,26,31） */
   step_begin("dswap: borderless window");
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      brush = CreateSolidBrush(RGB(26, 26, 31));
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = brush;
      wc.lpszClassName = "d3d11probe-dswap";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-dswap", "d3d11probe -dswap", WS_POPUP, mx, my, (int)w,
                             (int)h, NULL, NULL, hi, NULL);
      if (hwnd == NULL) {
         const DWORD gle = GetLastError();
         char msg[96];
         snprintf(msg, sizeof(msg), "CreateWindowEx failed, gle=%lu", (unsigned long)gle);
         step_fail(msg);
         fail_reason = "CreateWindowEx";
         goto out;
      }
      dc_no_round_corners(hwnd); /* Windows 11 不切圆角，四角不留桌面 */
      step_ok();
   }

   /* 设备 → 适配器 → 工厂 → IDXGIFactoryMedia；输出能力先逐个打一行 */
   step_begin("dswap: composition surface and decode swapchain");
   what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      outputs = mpoyuv_print_outputs("overlay_support", ad, dev, fmt, "NV12", g_dswap_cs);
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (SUCCEEDED(hr) && fac != NULL) {
      what = "QueryInterface(IDXGIFactoryMedia)";
      hr = fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactoryMedia, (void **)&fmedia);
   }
   if (outputs == 0u) {
      printf("\n    dswap outputs 0 (adapter has no outputs; CheckOverlaySupport=n/a "
             "CheckOverlayColorSpaceSupport=n/a)");
   }
   if (fmedia == NULL) {
      skip = 1;
      skip_hr = FAILED(hr) ? hr : E_NOINTERFACE;
      skip_reason = what;
      goto out;
   }
   /* dcomp.dll 动态取：surface handle 与 DComp 设备都用它的导出（导入表白名单里没有它） */
   if (SUCCEEDED(hr)) {
      what = "LoadLibrary(dcomp.dll)";
      dcm = LoadLibraryA("dcomp.dll");
      if (dcm == NULL) {
         hr = HRESULT_FROM_WIN32(GetLastError());
      }
   }
   if (SUCCEEDED(hr)) {
      what = "GetProcAddress(DCompositionCreateSurfaceHandle / DCompositionCreateDevice)";
      dc_surf = (PFN_PDC_CREATESURFACEHANDLE)(void *)(uintptr_t)GetProcAddress(dcm, "DCompositionCreateSurfaceHandle");
      dc_create = (PFN_PDC_CREATEDEVICE)(void *)(uintptr_t)GetProcAddress(dcm, "DCompositionCreateDevice");
      if (dc_surf == NULL || dc_create == NULL) {
         hr = HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
      }
   }
   if (SUCCEEDED(hr)) {
      what = "DCompositionCreateSurfaceHandle";
      hr = dc_surf((DWORD)GENERIC_ALL, NULL, &surf);
   }
   if (FAILED(hr) || surf == NULL) {
      skip = 1;
      skip_hr = FAILED(hr) ? hr : E_HANDLE;
      skip_reason = what;
      goto out;
   }

   /* 解码纹理数组：NV12、BIND_DECODER、不共享。建不成时（WARP 没有解码器）SKIP */
   {
      D3D11_TEXTURE2D_DESC td;
      memset(&td, 0, sizeof(td));
      td.Width = tw;
      td.Height = th;
      td.MipLevels = 1;
      td.ArraySize = slices;
      td.Format = fmt;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_DECODER;
      td.MiscFlags = 0;
      what = "CreateTexture2D (NV12 decoder array)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &decode);
      if (SUCCEEDED(hr) && decode != NULL) {
         what = "QueryInterface(IDXGIResource)";
         hr = decode->lpVtbl->QueryInterface((ID3D11Texture2D *)decode, &IID_IDXGIResource, (void **)&decode_res);
      }
      if (FAILED(hr) || decode == NULL || decode_res == NULL) {
         skip = 1;
         skip_hr = FAILED(hr) ? hr : E_FAIL;
         skip_reason = what;
         goto out;
      }
      printf("\n    dswap texture %ux%u array=%u format=NV12 bind=DECODER misc=0", tw, th, slices);

      /* 单层 NV12、BIND_RENDER_TARGET 的中间纹理：视频处理器的输出 */
      memset(&td, 0, sizeof(td));
      td.Width = tw;
      td.Height = th;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = fmt;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (NV12 video processor output)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &mid);
      if (FAILED(hr) || mid == NULL) {
         skip = 1;
         skip_hr = FAILED(hr) ? hr : E_FAIL;
         skip_reason = what;
         goto out;
      }
   }

   /* 解码交换链：缓冲区就是上面那份数组，格式由子资源的格式决定 */
   {
      DXGI_DECODE_SWAP_CHAIN_DESC dsd;
      memset(&dsd, 0, sizeof(dsd));
      dsd.Flags = DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO;
      what = "CreateDecodeSwapChainForCompositionSurfaceHandle";
      hr = fmedia->lpVtbl->CreateDecodeSwapChainForCompositionSurfaceHandle(fmedia, (IUnknown *)dev, surf, &dsd,
                                                                           decode_res, NULL, &dsc);
      if (FAILED(hr) || dsc == NULL) {
         skip = 1;
         skip_hr = FAILED(hr) ? hr : E_FAIL;
         skip_reason = what;
         goto out;
      }
      printf("\n    dswap swapchain %ux%u texture %ux%u slices=%u format=NV12 flags=FULLSCREEN_VIDEO restrict=none",
             w, h, tw, th, slices);
   }

   /* 源矩形取整份纹理，目的表面尺寸与目标矩形取整个窗口：目标矩形是目的表面内的像素坐标
    * [参考: ext-src\ms-sdk-api-capture-dswap\nf-dxgi1_3-idxgidecodeswapchain-settargetrect.md]，
    * 目的表面尺寸由 SetDestSize 定
    * [参考: ext-src\ms-sdk-api-capture-dswap\nf-dxgi1_3-idxgidecodeswapchain-setdestsize.md]。
    * 两个矩形都取屏上尺寸时，-scaled 的半尺寸纹理才由交换链拉伸到整个窗口。每次调用各打一行返回值，
    * 失败时写出画面后果；-scaled 下这四项是拉伸的前提，任一项失败都不判 PASS。 */
   {
      RECT rc;
      const UINT csflags = dswap_colorspace_flags(g_dswap_cs);
      HRESULT shr;

      rc.left = 0;
      rc.top = 0;
      rc.right = (LONG)tw;
      rc.bottom = (LONG)th;
      shr = dsc->lpVtbl->SetSourceRect(dsc, &rc);
      printf("\n    dswap set source=(0,0,%u,%u) hr=0x%08lx", tw, th, (unsigned long)shr);
      if (FAILED(shr)) {
         printf("\n    dswap set source failed: the source rect keeps its previous value, the %ux%u texture may be "
                "cropped or shifted", tw, th);
         if (g_mpo_scaled) {
            scaled_geometry_ok = 0;
         }
      }
      /* 先定目的表面尺寸，再设目标矩形：目标矩形按当前的目的表面校验，顺序反了会回 DXGI_ERROR_INVALID_CALL */
      shr = dsc->lpVtbl->SetDestSize(dsc, w, h);
      printf("\n    dswap set dest=%ux%u hr=0x%08lx", w, h, (unsigned long)shr);
      if (FAILED(shr)) {
         if (g_mpo_scaled) {
            printf("\n    dswap set dest failed: the destination surface keeps its previous size, the %ux%u texture is "
                   "not stretched to the %ux%u window; scaling did not take effect, the picture is 1:1 and markers are "
                   "not on-screen coordinates", tw, th, w, h);
         } else {
            printf("\n    dswap set dest failed: the destination surface keeps its previous size, so the picture may "
                   "not be laid out as %ux%u; markers are still on-screen coordinates from the window origin", w, h);
         }
         if (g_mpo_scaled) {
            scaled_geometry_ok = 0;
         }
      }
      rc.right = (LONG)w;
      rc.bottom = (LONG)h;
      shr = dsc->lpVtbl->SetTargetRect(dsc, &rc);
      printf("\n    dswap set target=(0,0,%u,%u) hr=0x%08lx", w, h, (unsigned long)shr);
      if (FAILED(shr)) {
         if (g_mpo_scaled) {
            printf("\n    dswap set target failed: the target rect keeps its previous value, the %ux%u window is not "
                   "filled; scaling did not take effect, the picture is 1:1 and markers are not on-screen coordinates",
                   w, h);
         } else {
            printf("\n    dswap set target failed: the target rect keeps its previous value, so the picture may not "
                   "fill the %ux%u window; markers are still on-screen coordinates from the window origin", w, h);
         }
         if (g_mpo_scaled) {
            scaled_geometry_ok = 0;
         }
      }
      shr = dsc->lpVtbl->SetColorSpace(dsc, (DXGI_MULTIPLANE_OVERLAY_YCbCr_FLAGS)csflags);
      printf("\n    dswap set colorspace=%u flags=0x%x hr=0x%08lx", g_dswap_cs, csflags, (unsigned long)shr);
      if (FAILED(shr)) {
         printf("\n    dswap set colorspace failed: the swap chain keeps its previous color space, colors and "
                "levels may be wrong");
         if (g_mpo_scaled) {
            scaled_geometry_ok = 0;
         }
      }
      if (!scaled_geometry_ok) {
         char msg[192];
         snprintf(msg, sizeof(msg), "decode swap chain geometry not set (see the 'dswap set' lines); -scaled draws "
                  "a %ux%u texture in a %ux%u window, so the picture is 1:1 and markers are not on-screen "
                  "coordinates", tw, th, w, h);
         step_fail(msg);
         fail_reason = "scaled swapchain geometry";
      }
   }

   /* 交换链画面挂到 DirectComposition 的 visual 上。这一段失败说明本机没有可用的合成链路
    * （DWM 不在、会话 0、驱动不收）：SKIP 并带返回码 */
   step_begin("dswap: direct composition visual");
   what = "DCompositionCreateDevice";
   hr = dc_create(dxdev, &PDC_IID_IDCompositionDevice, (void **)&dcd);
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::CreateTargetForHwnd";
      hr = dcd->lpVtbl->CreateTargetForHwnd(dcd, hwnd, TRUE, &dct);
   }
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::CreateSurfaceFromHandle";
      hr = dcd->lpVtbl->CreateSurfaceFromHandle(dcd, surf, &dcsurf);
   }
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::CreateVisual";
      hr = dcd->lpVtbl->CreateVisual(dcd, &dcv);
   }
   if (SUCCEEDED(hr) && dcv != NULL) {
      what = "IDCompositionVisual::SetContent(surface)";
      hr = dcv->lpVtbl->SetContent(dcv, dcsurf);
   }
   if (SUCCEEDED(hr) && dct != NULL && dcv != NULL) {
      what = "IDCompositionTarget::SetRoot";
      hr = dct->lpVtbl->SetRoot(dct, dcv);
   }
   if (SUCCEEDED(hr) && dcd != NULL) {
      what = "IDCompositionDevice::Commit";
      hr = dcd->lpVtbl->Commit(dcd);
   }
   if (FAILED(hr) || dcd == NULL || dct == NULL || dcv == NULL || dcsurf == NULL) {
      skip = 1;
      skip_hr = FAILED(hr) ? hr : E_FAIL;
      skip_reason = what;
      goto out;
   }
   swap_ok = 1;
   step_ok();

   /* 方块纹理：整块同一颜色，只清一次 */
   {
      D3D11_TEXTURE2D_DESC td;
      const float bc[4] = { MPO_BLOCK_R, MPO_BLOCK_G, MPO_BLOCK_B, 1.0f };
      memset(&td, 0, sizeof(td));
      td.Width = bs;
      td.Height = bs;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (block)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &block);
      if (SUCCEEDED(hr) && block != NULL) {
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)block, NULL, &block_rtv);
      }
      if (SUCCEEDED(hr) && block_rtv != NULL) {
         ctx->lpVtbl->ClearRenderTargetView(ctx, block_rtv, bc);
      }
   }
   if (FAILED(hr) || block == NULL || block_rtv == NULL) {
      char msg[160];
      snprintf(msg, sizeof(msg), "block texture setup failed: %s hr=0x%08lx", what, (unsigned long)hr);
      step_fail(msg);
      fail_reason = "block texture";
      goto out;
   }

   /* BGRA 画布与视频处理器：BGRA 画布 → NV12 中间纹理，输出颜色空间按 -cs */
   {
      D3D11_TEXTURE2D_DESC td;
      D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd;
      D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd;
      D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd;
      RECT rc;

      step_begin("dswap: video processor (NV12)");
      memset(&td, 0, sizeof(td));
      td.Width = tw;
      td.Height = th;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (BGRA picture)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &bgra);
      if (SUCCEEDED(hr) && bgra != NULL) {
         what = "CreateRenderTargetView (BGRA picture)";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bgra, NULL, &bgra_rtv);
      }
      if (FAILED(hr) || bgra == NULL || bgra_rtv == NULL) {
         char msg[160];
         snprintf(msg, sizeof(msg), "BGRA picture setup failed: %s hr=0x%08lx", what, (unsigned long)hr);
         step_fail(msg);
         fail_reason = "BGRA picture";
         goto out;
      }
      /* 设备没有可用的视频处理器时（WARP 一类）这条链路无从检验，与 -mpoyuv 同口径 SKIP */
      what = "QueryInterface(ID3D11VideoDevice)";
      hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D11VideoDevice, (void **)&vdev);
      if (SUCCEEDED(hr) && vdev != NULL) {
         what = "QueryInterface(ID3D11VideoContext)";
         hr = ctx->lpVtbl->QueryInterface(ctx, &IID_ID3D11VideoContext, (void **)&vctx);
      }
      if (SUCCEEDED(hr) && vctx != NULL) {
         vctx1 = NULL;
         if (SUCCEEDED(ctx->lpVtbl->QueryInterface(ctx, &IID_ID3D11VideoContext1, (void **)&vctx1)) && vctx1 != NULL) {
            vp_iface = "ID3D11VideoContext1";
         } else {
            vctx1 = NULL;
            vp_iface = "ID3D11VideoContext";
         }
      }
      memset(&cd, 0, sizeof(cd));
      cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
      cd.InputWidth = tw;
      cd.InputHeight = th;
      cd.OutputWidth = tw;
      cd.OutputHeight = th;
      cd.InputFrameRate.Numerator = 30;
      cd.InputFrameRate.Denominator = 1;
      cd.OutputFrameRate.Numerator = 30;
      cd.OutputFrameRate.Denominator = 1;
      cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
      what = "CreateVideoProcessorEnumerator";
      if (SUCCEEDED(hr) && vdev != NULL) {
         hr = vdev->lpVtbl->CreateVideoProcessorEnumerator(vdev, &cd, &vpen);
      }
      if (SUCCEEDED(hr) && vpen != NULL) {
         what = "CreateVideoProcessor";
         hr = vdev->lpVtbl->CreateVideoProcessor(vdev, vpen, 0, &vp);
      }
      memset(&ivd, 0, sizeof(ivd));
      ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
      if (SUCCEEDED(hr) && vpen != NULL) {
         what = "CreateVideoProcessorInputView";
         hr = vdev->lpVtbl->CreateVideoProcessorInputView(vdev, (ID3D11Resource *)bgra, vpen, &ivd, &vin);
      }
      memset(&ovd, 0, sizeof(ovd));
      ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
      if (SUCCEEDED(hr) && vpen != NULL) {
         what = "CreateVideoProcessorOutputView(NV12)";
         hr = vdev->lpVtbl->CreateVideoProcessorOutputView(vdev, (ID3D11Resource *)mid, vpen, &ovd, &vout);
      }
      if (FAILED(hr) || vdev == NULL || vctx == NULL || vpen == NULL || vp == NULL || vin == NULL || vout == NULL) {
         skip = 1;
         skip_hr = FAILED(hr) ? hr : E_FAIL;
         skip_reason = what;
         goto out;
      }
      /* 每次 Blt 前重设状态：输入 RGB 全幅、输出取 -cs，矩形取全帧 */
      rc.left = 0;
      rc.top = 0;
      rc.right = (LONG)tw;
      rc.bottom = (LONG)th;
      vctx->lpVtbl->VideoProcessorSetStreamFrameFormat(vctx, vp, 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
      vctx->lpVtbl->VideoProcessorSetStreamSourceRect(vctx, vp, 0, TRUE, &rc);
      vctx->lpVtbl->VideoProcessorSetStreamDestRect(vctx, vp, 0, TRUE, &rc);
      vctx->lpVtbl->VideoProcessorSetOutputTargetRect(vctx, vp, TRUE, &rc);
      if (vctx1 != NULL) {
         vctx1->lpVtbl->VideoProcessorSetStreamColorSpace1(vctx1, vp, 0, DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709);
         vctx1->lpVtbl->VideoProcessorSetOutputColorSpace1(vctx1, vp, (DXGI_COLOR_SPACE_TYPE)g_dswap_cs);
      } else {
         D3D11_VIDEO_PROCESSOR_COLOR_SPACE in_cs, out_cs;
         memset(&in_cs, 0, sizeof(in_cs)); /* 全幅 RGB */
         memset(&out_cs, 0, sizeof(out_cs));
         out_cs.YCbCr_Matrix = (g_dswap_cs == 6u || g_dswap_cs == 7u) ? 0u : 1u; /* 0 = BT.601, 1 = BT.709 */
         out_cs.Nominal_Range = (g_dswap_cs == 6u || g_dswap_cs == 8u) ? 1u : 2u; /* 1 = 16..235, 2 = 0..255 */
         vctx->lpVtbl->VideoProcessorSetStreamColorSpace(vctx, vp, 0, &in_cs);
         vctx->lpVtbl->VideoProcessorSetOutputColorSpace(vctx, vp, &out_cs);
      }
      step_ok();
      printf("\n    dswap video processor input=RGB_FULL_G22_NONE_P709 output=%u interface=%s", g_dswap_cs,
             vp_iface);
   }

   /* 逐层画方块、转成 NV12、拷进数组的第 k 层；拷完打一行屏上标记位置供脚本比对 */
   step_begin("dswap: slice pictures");
   slices_ok = 1;
   {
      const uint32_t by = (th - bs) / 2u;
      for (uint32_t k = 0; k < slices; k++) {
         const uint32_t bx = x0 + k * spacing;
         HRESULT bhr;
         D3D11_VIDEO_PROCESSOR_STREAM st;

         ctx->lpVtbl->ClearRenderTargetView(ctx, bgra_rtv, bg);
         ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)bgra, 0, bx, by, 0, (ID3D11Resource *)block, 0,
                                            NULL);
         memset(&st, 0, sizeof(st));
         st.Enable = TRUE;
         st.OutputIndex = 0;
         st.pInputSurface = vin;
         bhr = vctx->lpVtbl->VideoProcessorBlt(vctx, vp, vout, 0, 1, &st);
         if (SUCCEEDED(bhr)) {
            ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)decode, k, 0, 0, 0, (ID3D11Resource *)mid, 0,
                                               NULL);
         }
         printf("\n    dswap slice %u marker x=%ld y=%ld size=%u hr=0x%08lx", k, (long)(mx + (LONG)(bx * ratio)),
                (long)(my + (LONG)(by * ratio)), bs * ratio, (unsigned long)bhr);
         if (FAILED(bhr)) {
            char msg[160];
            snprintf(msg, sizeof(msg), "slice %u video processor blit failed, hr=0x%08lx (picture incomplete)", k,
                     (unsigned long)bhr);
            step_fail(msg);
            slices_ok = 0;
            fail_reason = "slice picture";
            goto out;
         }
      }
   }
   step_ok();
   printf("\n    dswap picture background=0.10,0.10,0.12 block=%ux%u color=0.00,0.80,0.70 slices=%u spacing=%u "
          "period=%u ms",
          bs, bs, slices, spacing, DSWAP_PERIOD_MS);

   /* 叠加模式的采样接口：解码交换链继承自 IUnknown，取不到 IDXGISwapChainMedia 时每秒记一次 other */
   {
      const HRESULT mhr = dsc->lpVtbl->QueryInterface(dsc, &IID_IDXGISwapChainMedia, (void **)&media);
      if (FAILED(mhr)) {
         media = NULL;
         printf("\n    dswap media IDXGISwapChainMedia unavailable, hr=0x%08lx; CompositionMode counting other",
                (unsigned long)mhr);
      }
   }

   /* 首帧在显示窗口之前就交上去：窗口出现时已经是深灰底加第 0 层的方块，不出现黑底或白底
    * （P0 防闪烁规则与"窗口出现即深灰"的口径，见 docs/testing/display-safety.md） */
   step_begin("dswap: first frame before showing");
   hr = dsc->lpVtbl->PresentBuffer(dsc, 0, 1, 0);
   printf("\n    dswap present n=%u slice=0 hr=0x%08lx (before showing the window)", presents, (unsigned long)hr);
   if (FAILED(hr)) {
      char msg[160];
      snprintf(msg, sizeof(msg), "first PresentBuffer (slice 0) failed, hr=0x%08lx; window not shown",
               (unsigned long)hr);
      step_fail(msg);
      presents_ok = 0;
      fail_reason = "PresentBuffer (first frame)";
      goto out;
   }
   presents++;
   step_ok();

   /* 窗口出现时就是深灰（类背景刷 + cloak + DwmFlush），从这一刻起算显示时间 */
   win_show_dark(hwnd);
   win_pump();

   /* 每 500 ms 交下一层，层号循环（第 0 层已经交过） */
   step_begin("dswap: presenting slices");
   presents_ok = 1;
   {
      LARGE_INTEGER t0;
      uint32_t next_sample = 1000u;
      uint32_t k = 1u % slices;
      uint32_t present_failed = 0;
      const double dur_ms = (double)g_dswap_seconds * 1000.0;

      QueryPerformanceCounter(&t0);
      for (;;) {
         LARGE_INTEGER now;
         double el;
         /* 先等够一次换层的间隔，再交下一层：全流程换层不快于每 500 ms */
         Sleep(DSWAP_PERIOD_MS);
         win_pump();
         QueryPerformanceCounter(&now);
         el = (double)(now.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
         if (el >= (double)next_sample) {
            if (media != NULL) {
               mpo_sample_mode("dswap", media, &modes);
            } else {
               modes.na++;
            }
            next_sample += 1000u;
         }
         hr = dsc->lpVtbl->PresentBuffer(dsc, k, 1, 0);
         if (presents < DSWAP_PRESENT_LINES || FAILED(hr)) {
            printf("\n    dswap present n=%u slice=%u hr=0x%08lx", presents, k, (unsigned long)hr);
         }
         if (FAILED(hr)) {
            printf("\n    dswap present failed: slice=%u hr=0x%08lx (picture may be stale)", k, (unsigned long)hr);
            fflush(stdout);
            presents_ok = 0;
            present_failed++;
            fail_reason = "PresentBuffer";
            break;
         }
         /* 交帧行当即写出：脚本把标准输出重定向到文件，见到 n=1 一行（窗口已显示）才截图、见到结束行才认为
          * 窗口已撤。不写出时这些行留在 C 运行库 4096 字节的整块缓冲里，进程退出才落盘，截图落在撤窗之后 */
         fflush(stdout);
         presents++;
         k = (k + 1u) % slices;
         if (el >= dur_ms) {
            break;
         }
      }
      /* presents 含窗口显示之前的第 0 帧，与 dswap presents= 一行相同 */
      printf("\n    dswap present total=%u failed=%u", presents + present_failed, present_failed);
      if (presents_ok && presents < 2u * slices) {
         printf("\n    dswap too few presents: %u, need %u (2 x %u slices)", presents, 2u * slices, slices);
         presents_ok = 0;
         fail_reason = "too few presents";
      }
   }
   if (presents_ok) {
      step_ok();
   } else {
      char msg[128];
      snprintf(msg, sizeof(msg), "dswap presenting stopped: %s", fail_reason);
      step_fail(msg);
   }

out:
   printf("\n    dswap presents=%u slices=%u\n", presents, slices);
   printf("    dswap mode composed=%u overlay=%u none=%u failure=%u other=%u\n", modes.composed, modes.overlay,
          modes.none, modes.failure, modes.na);
   if (!skip && strcmp(fail_reason, "none") != 0) {
      printf("    dswap reason=%s\n", fail_reason);
   }
   if (skip) {
      printf("TEST %-14s SKIP hr=0x%08lx reason=%s\n", "dswap", (unsigned long)skip_hr, skip_reason);
   } else {
      count(swap_ok && slices_ok && presents_ok && scaled_geometry_ok, "dswap");
   }
   fflush(stdout); /* 结束行在撤窗之前写出，脚本据此判断窗口是否已撤 */
   if (hwnd != NULL) {
      win_retire(hwnd); /* 至少显示 1 秒，先隐藏再释放交换链：窗口不退回白底 */
   }
   FL_REL(media);
   FL_REL(dsc);
   FL_REL(dcsurf);
   FL_REL(dct);
   FL_REL(dcd);
   FL_REL(vout);
   FL_REL(vin);
   FL_REL(vp);
   FL_REL(vpen);
   FL_REL(vctx1);
   FL_REL(vctx);
   FL_REL(vdev);
   FL_REL(bgra_rtv);
   FL_REL(bgra);
   FL_REL(block_rtv);
   FL_REL(block);
   FL_REL(mid);
   FL_REL(decode_res);
   FL_REL(decode);
   FL_REL(fmedia);
   FL_REL(fac);
   FL_REL(ad);
   FL_REL(dxdev);
   if (surf != NULL) {
      CloseHandle(surf);
   }
   if (dcm != NULL) {
      FreeLibrary(dcm);
   }
   if (hwnd != NULL) {
      DestroyWindow(hwnd);
      win_pump();
   }
   if (brush != NULL) {
      DeleteObject(brush); /* 窗口都已销毁；类留到进程退出 */
   }
}

/* ---- -hdr10：HDR10 输出的屏上探针 ---------------------------------------------------------------------------
 * 在指定显示器上开一个盖满该显示器的无边框窗口 + 翻页模型交换链（3 缓冲、R10G10B10A2_UNORM、FLIP_DISCARD、
 * 窗口化），把交换链设成 RGB_FULL_G2084_NONE_P2020，并交 HDR10 静态元数据（BT.2020 原色、最大母版亮度
 * 600 cd/m2、MaxCLL 600、MaxFALL 400）。IDXGISwapChain3 的 CheckColorSpaceSupport / SetColorSpace1 与
 * IDXGISwapChain4 的 SetHDRMetaData 各打一行结果；接口取不到时打 n/a，不算失败。
 * 画面整段静止：深灰底（约 10 cd/m2）上一排四个 200x200 灰块，按 ST2084（PQ）编码约 100、200、400、
 * 600 cd/m2。每帧同一幅，不移动、不换色（P0 防闪烁规则，见 docs/testing/display-safety.md）。
 * 判据 hdr10：交换链建成、至少交一帧、Present 不失败。 */

#define HDR10_BLOCK_PX 200u
#define HDR10_BLOCK_GAP 40u
#define HDR10_BG_NITS 10.0
#define HDR10_BLOCK_NITS 100.0, 200.0, 400.0, 600.0

/* ST2084（PQ）编码：把绝对亮度（cd/m2）换成 0..1 的信号值，再按 10 位 UNORM 取整。
 * 常数取 SMPTE ST 2084 / BT.2100。画面用它在 R10G10B10A2_UNORM 交换链上表示 HDR 亮度。 */
static double
hdr10_pq_norm(double nits)
{
   const double m1 = 2610.0 / 16384.0;
   const double m2 = 2523.0 / 4096.0 * 128.0;
   const double c1 = 3424.0 / 4096.0;
   const double c2 = 2413.0 / 4096.0 * 32.0;
   const double c3 = 2392.0 / 4096.0 * 32.0;
   double y = nits / 10000.0;
   double ym;
   if (y < 0.0) {
      y = 0.0;
   } else if (y > 1.0) {
      y = 1.0;
   }
   ym = pow(y, m1);
   return pow((c1 + c2 * ym) / (1.0 + c3 * ym), m2);
}

static float
hdr10_pq_code(double nits)
{
   return (float)(hdr10_pq_norm(nits) * 1023.0 + 0.5) / 1023.0f;
}

/* -hdr10：盖满指定显示器的无边框窗口 + 10 位翻页模型交换链 + 静止的 PQ 灰阶画面。
 * 窗口出现时就是深灰（窗口类背景刷 26,26,31 + win_show_dark 的 cloak），首帧底色是 PQ 编码的约 10 cd/m²，
 * 符合 P0 防闪烁规则。 */
static void
run_hdr10(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   HWND hwnd = NULL;
   IDXGISwapChain *sc = NULL;
   IDXGISwapChain1 *sc1 = NULL;
   IDXGISwapChain3 *sc3 = NULL;
   IDXGISwapChain4 *sc4 = NULL;
   ID3D11Texture2D *bb = NULL;
   ID3D11Texture2D *block[4] = { NULL, NULL, NULL, NULL };
   ID3D11RenderTargetView *bb_rtv = NULL;
   ID3D11RenderTargetView *block_rtv[4] = { NULL, NULL, NULL, NULL };
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   IDXGIFactory2 *fac2 = NULL;
   HBRUSH brush = NULL;
   mpo_monitor_list mons;
   const double nits[4] = { HDR10_BLOCK_NITS };
   uint32_t bs = HDR10_BLOCK_PX, gap = HDR10_BLOCK_GAP;
   uint32_t w = 0u, h = 0u, total = 0u, x0 = 0u, y0 = 0u;
   LONG mx = 0, my = 0, mon_w = 0, mon_h = 0;
   int mon_idx = -1;
   int swap_ok = 0, blocks_ok = 1, frames_ok = 0;
   uint32_t frames = 0u;
   HRESULT last_hr = S_OK;
   HRESULT hr = S_OK;
   const char *what = "";
   float bg[4];

   memset(&mons, 0, sizeof(mons));
   bg[0] = bg[1] = bg[2] = hdr10_pq_code(HDR10_BG_NITS);
   bg[3] = 1.0f;

   /* 建窗口之前设 DPI 感知：否则缩放不是 100% 时显示器矩形是逻辑尺寸，窗口盖不满显示器 */
   {
      DWORD gle = 0;
      const int lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 2) {
         printf("    hdr10 dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)\n");
      } else if (lvl == 1) {
         printf("    hdr10 dpi system aware (SetProcessDPIAware fallback)\n");
      } else {
         printf("    hdr10 dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }

   /* 显示器列表与目标显示器：与 -mpo 同一套选择（-display N 从 1 起，缺省主显示器） */
   step_begin("hdr10: monitor selection");
   EnumDisplayMonitors(NULL, NULL, mpo_monitor_cb, (LPARAM)&mons);
   for (unsigned i = 0; i < mons.n; i++) {
      printf("\n    hdr10 monitor[%u] %ldx%ld at (%ld,%ld) primary=%d", i + 1,
             (long)(mons.m[i].rc.right - mons.m[i].rc.left),
             (long)(mons.m[i].rc.bottom - mons.m[i].rc.top), (long)mons.m[i].rc.left, (long)mons.m[i].rc.top,
             mons.m[i].primary);
   }
   if (mons.n == 0u) {
      step_fail("EnumDisplayMonitors found no monitor");
      goto out;
   }
   if (g_mpo_display >= 1) {
      if ((unsigned)g_mpo_display > mons.n) {
         char msg[128];
         snprintf(msg, sizeof(msg), "-display %d out of range: %u monitor(s) found", g_mpo_display, mons.n);
         step_fail(msg);
         goto out;
      }
      mon_idx = g_mpo_display - 1;
   } else {
      for (unsigned i = 0; i < mons.n; i++) {
         if (mons.m[i].primary) {
            mon_idx = (int)i;
            break;
         }
      }
      if (mon_idx < 0) {
         mon_idx = 0; /* 没有主屏标记时用第 1 个 */
      }
   }
   mon_w = mons.m[mon_idx].rc.right - mons.m[mon_idx].rc.left;
   mon_h = mons.m[mon_idx].rc.bottom - mons.m[mon_idx].rc.top;
   if (mon_w <= 0 || mon_h <= 0) {
      step_fail("selected monitor reports an empty rectangle");
      goto out;
   }
   w = (uint32_t)mon_w;
   h = (uint32_t)mon_h;
   mx = mons.m[mon_idx].rc.left;
   my = mons.m[mon_idx].rc.top;
   printf("\n    hdr10 window %ux%u at (%ld,%ld) on monitor[%d] covers the monitor", w, h, (long)mx, (long)my,
          mon_idx + 1);
   step_ok();

   /* 四个 200x200 灰块一排居中；显示器比这一排窄时收窄间距或方块 */
   total = 4u * bs + 3u * gap;
   if (total > w) {
      if (4u * bs >= w) {
         bs = w / 4u;
         if (bs == 0u) {
            bs = 1u;
         }
         gap = 0u;
      } else {
         gap = (w - 4u * bs) / 3u;
      }
      total = 4u * bs + 3u * gap;
   }
   x0 = (w - total) / 2u;
   y0 = h > bs ? (h - bs) / 2u : 0u;

   /* 设备 → 适配器 → 工厂（-mpo 同款） */
   step_begin("hdr10: adapter and factory");
   what = "QueryInterface(IDXGIDevice) / GetAdapter / GetParent(IDXGIFactory)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (SUCCEEDED(hr) && fac != NULL) {
      what = "QueryInterface(IDXGIFactory2)";
      hr = fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory2, (void **)&fac2);
   }
   if (FAILED(hr) || fac2 == NULL) {
      step_fail("device adapter / IDXGIFactory2 unavailable");
      goto out;
   }
   step_ok();

   /* 盖满目标显示器的无边框窗口；窗口类背景刷是深灰 26,26,31，首帧底色是 PQ 编码的约 10 cd/m² */
   step_begin("hdr10: borderless full-screen window");
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      brush = CreateSolidBrush(RGB(26, 26, 31));
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = brush;
      wc.lpszClassName = "d3d11probe-hdr10";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-hdr10", "d3d11probe -hdr10", WS_POPUP, mx, my, (int)w,
                             (int)h, NULL, NULL, hi, NULL);
      if (hwnd == NULL) {
         const DWORD gle = GetLastError();
         char msg[96];
         snprintf(msg, sizeof(msg), "CreateWindowEx failed, gle=%lu", (unsigned long)gle);
         step_fail(msg);
         goto out;
      }
      dc_no_round_corners(hwnd); /* Windows 11 不切圆角，四角不留桌面 */
      step_ok();
   }

   /* 翻页模型交换链：3 缓冲、R10G10B10A2_UNORM、单采样、窗口化，尺寸等于显示器 */
   step_begin("hdr10: flip-model swapchain");
   {
      DXGI_SWAP_CHAIN_DESC1 sd;
      memset(&sd, 0, sizeof(sd));
      sd.Width = w;
      sd.Height = h;
      sd.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
      sd.SampleDesc.Count = 1;
      sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      sd.BufferCount = 3;
      sd.Scaling = DXGI_SCALING_STRETCH; /* hwnd 交换链用 STRETCH；窗口与缓冲同尺寸，不拉伸 */
      sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
      sd.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      what = "CreateSwapChainForHwnd (FLIP_DISCARD, 3 buffers, R10G10B10A2_UNORM)";
      hr = fac2->lpVtbl->CreateSwapChainForHwnd(fac2, (IUnknown *)dev, hwnd, &sd, NULL, NULL, &sc1);
      if (SUCCEEDED(hr) && sc1 != NULL) {
         sc = (IDXGISwapChain *)sc1; /* IDXGISwapChain1 的 vtable 以 IDXGISwapChain 开头 */
      }
   }
   if (SUCCEEDED(hr) && sc != NULL) {
      what = "GetBuffer(0)";
      hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
   }
   if (SUCCEEDED(hr) && bb != NULL) {
      what = "CreateRenderTargetView (back buffer)";
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &bb_rtv);
   }
   if (FAILED(hr) || sc == NULL || bb_rtv == NULL) {
      step_fail("swapchain / back buffer setup failed");
      goto out;
   }
   swap_ok = 1;
   step_ok();

   /* 四个灰块各一张 200x200 纹理，按 ST2084 编码清成目标亮度；每帧只拷贝，不再改内容 */
   step_begin("hdr10: PQ gray blocks");
   for (uint32_t i = 0u; i < 4u; i++) {
      D3D11_TEXTURE2D_DESC td;
      float bc[4];
      memset(&td, 0, sizeof(td));
      td.Width = bs;
      td.Height = bs;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_R10G10B10A2_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      what = "CreateTexture2D (block)";
      hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &block[i]);
      if (SUCCEEDED(hr) && block[i] != NULL) {
         what = "CreateRenderTargetView (block)";
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)block[i], NULL, &block_rtv[i]);
      }
      if (FAILED(hr) || block_rtv[i] == NULL) {
         blocks_ok = 0;
         break;
      }
      bc[0] = bc[1] = bc[2] = hdr10_pq_code(nits[i]);
      bc[3] = 1.0f;
      ctx->lpVtbl->ClearRenderTargetView(ctx, block_rtv[i], bc);
   }
   if (!blocks_ok) {
      char msg[160];
      snprintf(msg, sizeof(msg), "%s failed, hr=0x%08lx", what, (unsigned long)hr);
      step_fail(msg);
      goto out;
   }
   step_ok();

   /* 颜色空间与 HDR 元数据：三个接口各一行；取不到打 n/a，不进判据 */
   {
      const HRESULT q3 = sc->lpVtbl->QueryInterface(sc, &IID_IDXGISwapChain3, (void **)&sc3);
      if (SUCCEEDED(q3) && sc3 != NULL) {
         UINT support = 0u;
         HRESULT chr = sc3->lpVtbl->CheckColorSpaceSupport(sc3, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020,
                                                           &support);
         if (SUCCEEDED(chr)) {
            printf("    hdr10 colorspace CheckColorSpaceSupport(RGB_FULL_G2084_NONE_P2020)=0x%08lx support=0x%x\n",
                   (unsigned long)chr, support);
         } else {
            printf("    hdr10 colorspace CheckColorSpaceSupport(RGB_FULL_G2084_NONE_P2020)=0x%08lx support=n/a\n",
                   (unsigned long)chr);
         }
         chr = sc3->lpVtbl->SetColorSpace1(sc3, DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
         printf("    hdr10 colorspace SetColorSpace1(RGB_FULL_G2084_NONE_P2020)=0x%08lx\n", (unsigned long)chr);
      } else {
         printf("    hdr10 colorspace CheckColorSpaceSupport(RGB_FULL_G2084_NONE_P2020)=n/a "
                "(IDXGISwapChain3 unavailable, hr=0x%08lx)\n",
                (unsigned long)q3);
         printf("    hdr10 colorspace SetColorSpace1(RGB_FULL_G2084_NONE_P2020)=n/a (IDXGISwapChain3 unavailable)\n");
      }
   }
   {
      const HRESULT q4 = sc->lpVtbl->QueryInterface(sc, &IID_IDXGISwapChain4, (void **)&sc4);
      if (SUCCEEDED(q4) && sc4 != NULL) {
         DXGI_HDR_METADATA_HDR10 md;
         memset(&md, 0, sizeof(md));
         /* BT.2020 原色与 D65 白点，单位 0.00002：0.708/0.292、0.170/0.797、0.131/0.046、0.3127/0.3290 */
         md.RedPrimary[0] = 35400u;   /* 0.708 */
         md.RedPrimary[1] = 14600u;   /* 0.292 */
         md.GreenPrimary[0] = 8500u;  /* 0.170 */
         md.GreenPrimary[1] = 39850u; /* 0.797 */
         md.BluePrimary[0] = 6550u;   /* 0.131 */
         md.BluePrimary[1] = 2300u;   /* 0.046 */
         md.WhitePoint[0] = 15635u;   /* 0.3127 */
         md.WhitePoint[1] = 16450u;   /* 0.3290 */
         md.MaxMasteringLuminance = 600u;
         md.MinMasteringLuminance = 0u;
         md.MaxContentLightLevel = 600u;
         md.MaxFrameAverageLightLevel = 400u;
         hr = sc4->lpVtbl->SetHDRMetaData(sc4, DXGI_HDR_METADATA_TYPE_HDR10, (UINT)sizeof(md), &md);
         printf("    hdr10 metadata SetHDRMetaData(HDR10, max=600 cd/m2, MaxCLL=600, MaxFALL=400, "
                "primaries=BT.2020)=0x%08lx\n",
                (unsigned long)hr);
      } else {
         printf("    hdr10 metadata SetHDRMetaData(HDR10, max=600 cd/m2, MaxCLL=600, MaxFALL=400, "
                "primaries=BT.2020)=n/a (IDXGISwapChain4 unavailable, hr=0x%08lx)\n",
                (unsigned long)q4);
      }
   }

   printf("    hdr10 swapchain %ux%u buffers=3 format=R10G10B10A2_UNORM sample=1 flip=FLIP_DISCARD windowed=1 "
          "monitor=%d\n",
          w, h, mon_idx + 1);
   printf("    hdr10 picture background=%.0f cd/m2 block=%ux%u x4 nits=100,200,400,600 static=1 hold=%u s\n",
          HDR10_BG_NITS, bs, bs, g_hdr10_hold);

   /* 窗口出现时就是深灰（类背景刷 + cloak + DwmFlush），从这一刻起算显示时间 */
   win_show_dark(hwnd);
   win_pump();

   step_begin("hdr10: static picture");
   {
      LARGE_INTEGER t0, now;
      const double hold_ms = (double)g_hdr10_hold * 1000.0;
      QueryPerformanceCounter(&t0);
      for (;;) {
         ctx->lpVtbl->ClearRenderTargetView(ctx, bb_rtv, bg);
         for (uint32_t i = 0u; i < 4u; i++) {
            ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)bb, 0u, x0 + i * (bs + gap), y0, 0u,
                                               (ID3D11Resource *)block[i], 0u, NULL);
         }
         last_hr = sc->lpVtbl->Present(sc, 1, 0);
         frames++;
         win_pump();
         Sleep(16);
         QueryPerformanceCounter(&now);
         if (FAILED(last_hr)) {
            break;
         }
         if ((double)(now.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart >= hold_ms && frames >= 1u) {
            break;
         }
      }
   }
   frames_ok = swap_ok && SUCCEEDED(last_hr) && frames >= 1u;
   if (frames_ok) {
      step_ok();
   } else {
      char msg[96];
      snprintf(msg, sizeof(msg), "Present failed, hr=0x%08lx (frames=%u)", (unsigned long)last_hr, frames);
      step_fail(msg);
   }

out:
   printf("\n    hdr10 frames=%u\n", frames);
   if (!swap_ok && what[0] != '\0') {
      printf("    %s failed, hr=0x%08lx\n", what, (unsigned long)hr);
   }
   if (hwnd != NULL) {
      win_retire(hwnd); /* 至少显示 1 秒，先隐藏再释放交换链：窗口不退回白底 */
   }
   for (uint32_t i = 0u; i < 4u; i++) {
      if (block_rtv[i] != NULL) {
         block_rtv[i]->lpVtbl->Release(block_rtv[i]);
      }
      if (block[i] != NULL) {
         block[i]->lpVtbl->Release(block[i]);
      }
   }
   if (bb_rtv != NULL) {
      bb_rtv->lpVtbl->Release(bb_rtv);
   }
   if (bb != NULL) {
      bb->lpVtbl->Release(bb);
   }
   if (sc4 != NULL) {
      sc4->lpVtbl->Release(sc4);
   }
   if (sc3 != NULL) {
      sc3->lpVtbl->Release(sc3);
   }
   if (sc != NULL) {
      sc->lpVtbl->Release(sc);
   }
   if (fac2 != NULL) {
      fac2->lpVtbl->Release(fac2);
   }
   if (fac != NULL) {
      fac->lpVtbl->Release(fac);
   }
   if (ad != NULL) {
      ad->lpVtbl->Release(ad);
   }
   if (dxdev != NULL) {
      dxdev->lpVtbl->Release(dxdev);
   }
   if (hwnd != NULL) {
      DestroyWindow(hwnd);
      win_pump();
   }
   if (brush != NULL) {
      DeleteObject(brush); /* 窗口都已销毁；类留到进程退出 */
   }
   count(frames_ok, "hdr10");
}

/* ---- -wsicaps：HDR / 10 位交换链、呈现等待与独占全屏的取证探针 --------------------------------------
 * 用途：换驱动包、换显示布置之后，按同一套动作复查 DXGI 一侧的事实：共享纹理的三种格式与句柄、
 * 输出的 HDR 状态、合成交换链的色彩空间与帧统计、窗口交换链的全屏切换、DirectComposition 视与
 * 窗口链的从属关系。探针不判对错：每段的返回值原样写出，段内的失败只记 hr，不打断后面的段。
 * 末行 RESULT 只按"各段都执行完"判，判的是探针自己的基础设施是否完整。
 * 画面：无边框窗口（缺省 480x270，-size 可改），客户区固定深灰 (26,26,31)，从窗口出现到结束不变；
 * 段 E 的合成链用 (30,30,36)，截图可以区分画面属于窗口链还是合成链。段 D 的窗口盖满主显示器、
 * 同为深灰，进入与离开全屏各一次，中间停留不少于 3 s，两段之间也间隔不少于 3 s。整段静止，
 * 不换色、不闪烁（P0 防闪烁规则，见 docs/testing/display-safety.md）。 */

#define WSICAPS_SIZE_W 480u     /* 窗口缺省客户区宽（-size 可改） */
#define WSICAPS_SIZE_H 270u     /* 窗口缺省客户区高 */
#define WSICAPS_TEX 256u        /* 段 A 的共享纹理边长 */
#define WSICAPS_MAIN_FRAMES 90u /* 段 B、D 主要呈现段落的帧数 */
#define WSICAPS_SHORT_FRAMES 30u /* 段 B、D 次要段落与最小化 / 遮挡时的帧数 */
#define WSICAPS_FS_HOLD_MS 3000u /* 进入与离开全屏之间至少停留的时间 */
#define WSICAPS_PASS_GAP_MS 3000u /* 段 D 两遍之间至少间隔的时间 */
#define WSICAPS_E_HOLD_MS 2000u  /* 段 E 每次切换画面归属之后至少停留的时间 */
#define WSICAPS_MAX_OUTPUTS 8u   /* 枚举适配器输出的上限 */

static int g_wsicaps;                 /* -wsicaps（HDR / 10 位交换链、呈现等待与独占全屏的取证） */
static uint32_t g_wsicaps_w = WSICAPS_SIZE_W; /* -size 给的窗口宽（-wsicaps 用，缺省 480） */
static uint32_t g_wsicaps_h = WSICAPS_SIZE_H; /* -size 给的窗口高（-wsicaps 用，缺省 270） */
static int g_size_given;              /* 给过 -size（-mpo / -mpoyuv / -wsicaps 共用窗口尺寸） */

/* 固定底色：(26,26,31) 是窗口、窗口链与段 B 合成链的颜色；(30,30,36) 是段 E 合成链的颜色 */
static const float WSICAPS_BG[4] = { 26.0f / 255.0f, 26.0f / 255.0f, 31.0f / 255.0f, 1.0f };
static const float WSICAPS_BG_E[4] = { 30.0f / 255.0f, 30.0f / 255.0f, 36.0f / 255.0f, 1.0f };

typedef HRESULT(WINAPI *PFN_WSICAPS_DWMFLUSH)(void);

/* 一帧一帧记下的统计。PresentCount 与 GetLastPresentCount 按翻转模型的文档是同一个计数，
 * 两者之差的最小与最大原样写出，便于看出它们是否一致。 */
typedef struct {
   unsigned frames;            /* 交帧次数（含 GetBuffer 失败的次数） */
   unsigned gfs_ok;            /* GetFrameStatistics 成功的次数 */
   unsigned gfs_disjoint;      /* DXGI_ERROR_FRAME_STATISTICS_DISJOINT 的次数 */
   unsigned gfs_fail;          /* 其它失败的次数 */
   HRESULT first_fail_hr;      /* 第一个其它失败的 hr */
   HRESULT last_fail_hr;       /* 最后一个其它失败的 hr */
   unsigned first_ok_frame;    /* 首次成功的帧号（1 起，0 = 没有成功过） */
   HRESULT last_gfs_hr;        /* 最后一次 GetFrameStatistics 的 hr */
   UINT last_count;            /* 最后一次 GetLastPresentCount 的值 */
   int diff_seen;              /* 有成功的统计时置 1 */
   int diff_min, diff_max;     /* PresentCount - GetLastPresentCount 的最小与最大 */
   int sync_seen;              /* 有成功的统计时置 1 */
   UINT sync_first, sync_last; /* 首个与最新的 SyncRefreshCount */
   HRESULT prev_gfs_hr;        /* 上一帧的两个 hr：只在变化时写一行 */
   HRESULT prev_last_hr;
   int prev_valid;
} wsicaps_stats;

static void
wsicaps_stats_clear(wsicaps_stats *st)
{
   memset(st, 0, sizeof(*st));
}

/* 交一帧：取后备缓冲、清成 clear、Present1(1,0)，随后放掉这一帧取到的引用。翻转模型的缓冲
 * 身份在 Present 之后可能变，留着引用会挡住后面的 ResizeBuffers。之后按 P0 的节奏泵消息并
 * 睡 16 ms。st 不为空时记下这一帧的 GetLastPresentCount 与 GetFrameStatistics，两者的 hr
 * 与上一帧不同时写一行。返回 Present1（或取缓冲）的 hr。 */
static HRESULT
wsicaps_frame(IDXGISwapChain1 *sc1, ID3D11Device *dev, ID3D11DeviceContext *ctx, const float clear[4],
              wsicaps_stats *st)
{
   ID3D11Texture2D *bb = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   DXGI_PRESENT_PARAMETERS pp;
   DXGI_FRAME_STATISTICS fs;
   UINT last = 0u;
   HRESULT hr;

   memset(&pp, 0, sizeof(pp));
   if (st != NULL) {
      st->frames++;
   }
   hr = sc1->lpVtbl->GetBuffer(sc1, 0, &IID_ID3D11Texture2D, (void **)&bb);
   if (SUCCEEDED(hr) && bb != NULL) {
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &rtv);
   }
   if (SUCCEEDED(hr) && rtv != NULL) {
      ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, clear);
      hr = sc1->lpVtbl->Present1(sc1, 1, 0, &pp);
   }
   FL_REL(rtv);
   FL_REL(bb);
   win_pump();
   Sleep(16);

   if (st != NULL) {
      const HRESULT hg = sc1->lpVtbl->GetFrameStatistics(sc1, &fs);
      const HRESULT hl = sc1->lpVtbl->GetLastPresentCount(sc1, &last);
      st->last_gfs_hr = hg;
      if (SUCCEEDED(hg)) {
         const int diff = (int)fs.PresentCount - (int)last;
         st->gfs_ok++;
         st->last_count = last;
         if (st->first_ok_frame == 0u) {
            st->first_ok_frame = st->frames;
         }
         if (!st->diff_seen) {
            st->diff_seen = 1;
            st->diff_min = diff;
            st->diff_max = diff;
         } else {
            if (diff < st->diff_min) {
               st->diff_min = diff;
            }
            if (diff > st->diff_max) {
               st->diff_max = diff;
            }
         }
         if (!st->sync_seen) {
            st->sync_seen = 1;
            st->sync_first = fs.SyncRefreshCount;
         }
         st->sync_last = fs.SyncRefreshCount;
      } else if (hg == DXGI_ERROR_FRAME_STATISTICS_DISJOINT) {
         st->gfs_disjoint++;
      } else {
         st->gfs_fail++;
         if (st->gfs_fail == 1u) {
            st->first_fail_hr = hg;
         }
         st->last_fail_hr = hg;
      }
      if (!st->prev_valid || hg != st->prev_gfs_hr || hl != st->prev_last_hr) {
         printf("\n    wsicaps frame %u GetFrameStatistics=0x%08lx GetLastPresentCount=0x%08lx last=%u", st->frames,
                (unsigned long)hg, (unsigned long)hl, last);
         st->prev_gfs_hr = hg;
         st->prev_last_hr = hl;
         st->prev_valid = 1;
      }
   }
   return hr;
}

/* 连续交 n 帧，Present 失败即停。返回最后一次 Present1 的 hr。 */
static HRESULT
wsicaps_frames(IDXGISwapChain1 *sc1, ID3D11Device *dev, ID3D11DeviceContext *ctx, const float clear[4],
               uint32_t n, wsicaps_stats *st)
{
   HRESULT hr = S_OK;
   for (uint32_t i = 0u; i < n; i++) {
      hr = wsicaps_frame(sc1, dev, ctx, clear, st);
      if (FAILED(hr)) {
         break;
      }
   }
   return hr;
}

/* 统计的一行汇总：成功次数、首次成功的帧号、DISJOINT 与其它失败的次数与 hr、最后一次计数、
 * 两个计数的差、SyncRefreshCount 是否前进。行尾不换行，由随后的 step_ok / step_fail 收尾。 */
static void
wsicaps_stats_print(const char *tag, const wsicaps_stats *st)
{
   printf("\n    wsicaps %s stats frames=%u gfs_ok=%u first_ok_frame=%u disjoint=%u gfs_fail=%u", tag, st->frames,
          st->gfs_ok, st->first_ok_frame, st->gfs_disjoint, st->gfs_fail);
   if (st->gfs_fail != 0u) {
      printf(" first_fail_hr=0x%08lx last_fail_hr=0x%08lx", (unsigned long)st->first_fail_hr,
             (unsigned long)st->last_fail_hr);
   }
   if (st->gfs_ok != 0u) {
      printf(" last_present=%u", st->last_count);
   }
   if (st->diff_seen) {
      printf(" diff_min=%d diff_max=%d", st->diff_min, st->diff_max);
   }
   if (st->sync_seen) {
      printf(" sync_refresh=%u->%u advanced=%d", st->sync_first, st->sync_last,
             st->sync_last != st->sync_first ? 1 : 0);
   } else {
      printf(" sync_refresh=n/a");
   }
}

/* 当前的两个计数与两个 hr。GetFrameStatistics 失败时 present 为 0（不可用）。 */
static void
wsicaps_counts(IDXGISwapChain1 *sc1, UINT *present, UINT *last, HRESULT *hg, HRESULT *hl)
{
   DXGI_FRAME_STATISTICS fs;
   UINT l = 0u;
   memset(&fs, 0, sizeof(fs));
   *hg = sc1->lpVtbl->GetFrameStatistics(sc1, &fs);
   *present = SUCCEEDED(*hg) ? fs.PresentCount : 0u;
   *hl = sc1->lpVtbl->GetLastPresentCount(sc1, &l);
   *last = SUCCEEDED(*hl) ? l : 0u;
}

/* 两个计数的一行，hr 不可用时写 n/a 与 hr。行尾不换行。 */
static void
wsicaps_counts_print(const char *what, HRESULT hg, UINT present, HRESULT hl, UINT last)
{
   printf("\n    wsicaps %s", what);
   if (SUCCEEDED(hg)) {
      printf(" present=%u", present);
   } else {
      printf(" present=n/a GetFrameStatistics=0x%08lx", (unsigned long)hg);
   }
   if (SUCCEEDED(hl)) {
      printf(" last=%u", last);
   } else {
      printf(" last=n/a GetLastPresentCount=0x%08lx", (unsigned long)hl);
   }
}

/* 停止呈现之后统计是否自行追上：等 100 ms 取一次，再调一次 DwmFlush 取一次（DXGI 文档要求
 * 支持硬件翻转队列的系统在 DwmFlush 之后统计才更新）。dwmapi 取不到时只睡一个刷新周期。 */
static void
wsicaps_stop_compare(IDXGISwapChain1 *sc1, const char *tag, PFN_WSICAPS_DWMFLUSH flush)
{
   UINT p1 = 0u, l1 = 0u, p2 = 0u, l2 = 0u;
   HRESULT hg1, hl1, hg2, hl2;
   char what[128];

   Sleep(100);
   wsicaps_counts(sc1, &p1, &l1, &hg1, &hl1);
   snprintf(what, sizeof(what), "%s stop +100 ms", tag);
   wsicaps_counts_print(what, hg1, p1, hl1, l1);
   if (flush != NULL) {
      flush();
   } else {
      Sleep(16);
   }
   wsicaps_counts(sc1, &p2, &l2, &hg2, &hl2);
   snprintf(what, sizeof(what), "%s stop +DwmFlush", tag);
   wsicaps_counts_print(what, hg2, p2, hl2, l2);
}

/* 边泵消息边睡 ms 毫秒：全屏下的呈现可能等窗口的消息线程，不能只 Sleep。 */
static void
wsicaps_pump_sleep(uint32_t ms)
{
   for (uint32_t el = 0u; el < ms; el += 20u) {
      win_pump();
      Sleep(20u);
   }
   win_pump();
}

/* 自 start（QPC）起至少停留 ms 毫秒，期间泵消息。 */
static void
wsicaps_hold_from(LARGE_INTEGER start, uint32_t ms)
{
   for (;;) {
      LARGE_INTEGER now;
      QueryPerformanceCounter(&now);
      const double el = (double)(now.QuadPart - start.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;
      if (el >= (double)ms) {
         break;
      }
      win_pump();
      Sleep(20);
   }
}

/* 先 cloak 再显示，用窗口类的深灰背景刷擦一遍，DwmFlush 之后取消 cloak：窗口出现时就是深灰。
 * 与 win_show_dark 相同，但不改 g_win_shown_at——那是主窗口"至少显示 1 秒"的计时起点，
 * 遮挡用的窗口不该改它（否则主窗口的保持时间会被重置）。 */
static void
wsicaps_show_dark_no_clock(HWND hwnd)
{
   typedef HRESULT(WINAPI * PFN_DWMSETATTR)(HWND h, DWORD attr, LPCVOID val, DWORD size);
   HMODULE m = LoadLibraryA("dwmapi.dll");
   PFN_DWMSETATTR set_attr = m ? (PFN_DWMSETATTR)(void *)(uintptr_t)GetProcAddress(m, "DwmSetWindowAttribute") : NULL;
   PFN_WSICAPS_DWMFLUSH flush = m ? (PFN_WSICAPS_DWMFLUSH)(void *)(uintptr_t)GetProcAddress(m, "DwmFlush") : NULL;
   const BOOL on = TRUE, off = FALSE;
   const int cloaked = set_attr != NULL && SUCCEEDED(set_attr(hwnd, 13u /* DWMWA_CLOAK */, &on, (DWORD)sizeof(on)));
   ShowWindow(hwnd, SW_SHOW);
   UpdateWindow(hwnd);
   GdiFlush();
   if (cloaked) {
      if (flush != NULL) {
         flush();
      }
      set_attr(hwnd, 13u /* DWMWA_CLOAK */, &off, (DWORD)sizeof(off));
   }
}

/* 建一个无边框置顶窗口（窗口类已用同一深灰背景刷注册），出现时就是深灰。record_clock 为真时
 * 由 win_show_dark 记下显示时刻（主窗口的"至少显示 1 秒"从这里算）。失败返回 NULL。 */
static HWND
wsicaps_make_window(const char *title, LONG x, LONG y, uint32_t w, uint32_t h, int record_clock)
{
   HWND hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-wsicaps", title, WS_POPUP, x, y, (int)w, (int)h, NULL,
                               NULL, GetModuleHandleA(NULL), NULL);
   if (hwnd == NULL) {
      return NULL;
   }
   dc_no_round_corners(hwnd); /* Windows 11 不切圆角，四角不留桌面 */
   if (record_clock) {
      win_show_dark(hwnd);
   } else {
      wsicaps_show_dark_no_clock(hwnd);
   }
   win_pump();
   return hwnd;
}

/* 把一个内容绑到窗口的合成目标上：建一个 visual、SetContent、SetRoot、Commit。失败时放掉并
 * 把 *out 置空。dcomp.dll 的接口按 C 视图调用，见 pdc_* 的声明。 */
static HRESULT
wsicaps_dcomp_bind(pdc_device *dcd, pdc_target *dct, IUnknown *content, pdc_visual **out)
{
   pdc_visual *v = NULL;
   HRESULT hr;

   *out = NULL;
   hr = dcd->lpVtbl->CreateVisual(dcd, &v);
   if (SUCCEEDED(hr) && v != NULL) {
      hr = v->lpVtbl->SetContent(v, content);
   }
   if (SUCCEEDED(hr) && v != NULL) {
      hr = dct->lpVtbl->SetRoot(dct, v);
   }
   if (SUCCEEDED(hr) && v != NULL) {
      hr = dcd->lpVtbl->Commit(dcd);
   }
   if (FAILED(hr) || v == NULL) {
      if (v != NULL) {
         v->lpVtbl->SetContent(v, NULL);
         dcd->lpVtbl->Commit(dcd);
         v->lpVtbl->Release(v);
      }
      return FAILED(hr) ? hr : E_FAIL;
   }
   *out = v;
   return S_OK;
}

/* 解除一个 visual 的内容并放掉它。先 SetContent(NULL) 再 Commit：窗口立刻退回窗口链或窗口类
 * 背景刷的内容，不会留着最后一帧挡住后面的判定。 */
static void
wsicaps_dcomp_unbind(pdc_device *dcd, pdc_visual **v)
{
   if (*v != NULL) {
      const HRESULT hset = (*v)->lpVtbl->SetContent(*v, NULL);
      if (SUCCEEDED(hset)) {
         dcd->lpVtbl->Commit(dcd);
      }
      (*v)->lpVtbl->Release(*v);
      *v = NULL;
   }
}

/* 段 A（不开窗口）：三种格式各建一张 256x256 的 SHARED | SHARED_NTHANDLE、
 * RENDER_TARGET | SHADER_RESOURCE 纹理并取 NT 句柄，打印两个 hr；再逐个输出打印 IDXGIOutput6
 * 的描述（设备名、矩形、BitsPerColor、ColorSpace、MaxLuminance）。 */
static void
wsicaps_segment_a(ID3D11Device *dev, IDXGIAdapter *ad)
{
   static const DXGI_FORMAT fmts[3] = { DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM,
                                        DXGI_FORMAT_R16G16B16A16_FLOAT };

   step_begin("wsicaps A: shared textures and outputs");
   for (unsigned i = 0u; i < 3u; i++) {
      D3D11_TEXTURE2D_DESC td;
      ID3D11Texture2D *tex = NULL;
      IDXGIResource1 *res1 = NULL;
      HANDLE handle = NULL;
      HRESULT htex, hqi = E_NOINTERFACE, hh = E_NOINTERFACE;

      memset(&td, 0, sizeof(td));
      td.Width = WSICAPS_TEX;
      td.Height = WSICAPS_TEX;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = fmts[i];
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
      htex = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &tex);
      if (SUCCEEDED(htex) && tex != NULL) {
         hqi = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&res1);
         if (SUCCEEDED(hqi) && res1 != NULL) {
            hh = res1->lpVtbl->CreateSharedHandle(res1, NULL,
                                                  DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE, NULL,
                                                  &handle);
         }
      }
      printf("\n    wsicaps A texture %s %ux%u CreateTexture2D=0x%08lx QueryInterface(IDXGIResource1)=0x%08lx "
             "CreateSharedHandle=0x%08lx handle=%s",
             fsfront_format_name(fmts[i]), WSICAPS_TEX, WSICAPS_TEX, (unsigned long)htex, (unsigned long)hqi,
             (unsigned long)hh, handle != NULL ? "yes" : "no");
      if (handle != NULL) {
         CloseHandle(handle);
      }
      FL_REL(res1);
      FL_REL(tex);
   }

   if (ad == NULL) {
      printf("\n    wsicaps A outputs n/a (no adapter object)");
   }
   for (UINT o = 0u; o < WSICAPS_MAX_OUTPUTS && ad != NULL; o++) {
      IDXGIOutput *out = NULL;
      IDXGIOutput6 *o6 = NULL;
      DXGI_OUTPUT_DESC1 d1;
      char name[96] = "?";
      HRESULT hq;

      if (FAILED(ad->lpVtbl->EnumOutputs(ad, o, &out)) || out == NULL) {
         break;
      }
      memset(&d1, 0, sizeof(d1));
      hq = out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput6, (void **)&o6);
      if (SUCCEEDED(hq) && o6 != NULL) {
         const HRESULT hd1 = o6->lpVtbl->GetDesc1(o6, &d1);
         wdesc_to_utf8(d1.DeviceName, name, sizeof(name));
         if (SUCCEEDED(hd1)) {
            printf("\n    wsicaps A output[%u] \"%s\" rect=(%ld,%ld)-(%ld,%ld) bpc=%u color_space=%u "
                   "max_luminance=%.1f GetDesc1=0x%08lx",
                   o, name, (long)d1.DesktopCoordinates.left, (long)d1.DesktopCoordinates.top,
                   (long)d1.DesktopCoordinates.right, (long)d1.DesktopCoordinates.bottom, d1.BitsPerColor,
                   (unsigned)d1.ColorSpace, (double)d1.MaxLuminance, (unsigned long)hd1);
         } else {
            printf("\n    wsicaps A output[%u] \"%s\" GetDesc1=0x%08lx", o, name, (unsigned long)hd1);
         }
      } else {
         printf("\n    wsicaps A output[%u] QueryInterface(IDXGIOutput6)=0x%08lx desc=n/a", o, (unsigned long)hq);
      }
      FL_REL(o6);
      FL_REL(out);
   }
   step_ok();
}

static const char *
wsicaps_color_space_name(DXGI_COLOR_SPACE_TYPE cs)
{
   switch (cs) {
   case DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709: return "RGB_FULL_G22_NONE_P709";
   case DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709: return "RGB_FULL_G10_NONE_P709";
   case DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020: return "RGB_FULL_G2084_NONE_P2020";
   default: return "other";
   }
}

/* 一条合成交换链的三种色彩空间与 HDR 元数据：0、1、12 各调一遍 CheckColorSpaceSupport、
 * SetColorSpace1 与 SetHDRMetaData（元数据是 BT.2020 原色、最大母版亮度 600 cd/m2、MaxCLL 600、
 * MaxFALL 400）。接口取不到时 hr 写取接口的返回值，support 写 n/a。只记录，不影响后面的段。 */
static void
wsicaps_color_spaces(IDXGISwapChain1 *sc1, const char *tag)
{
   static const DXGI_COLOR_SPACE_TYPE css[3] = { DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709,
                                                 DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709,
                                                 DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 };
   DXGI_HDR_METADATA_HDR10 md;
   IDXGISwapChain3 *sc3 = NULL;
   IDXGISwapChain4 *sc4 = NULL;
   HRESULT hq3, hq4;

   memset(&md, 0, sizeof(md));
   /* BT.2020 原色与 D65 白点，单位 0.00002；亮度单位尼特（最小母版亮度为 1/10000 尼特） */
   md.RedPrimary[0] = 35400u;   /* 0.708 */
   md.RedPrimary[1] = 14600u;   /* 0.292 */
   md.GreenPrimary[0] = 8500u;  /* 0.170 */
   md.GreenPrimary[1] = 39850u; /* 0.797 */
   md.BluePrimary[0] = 6550u;   /* 0.131 */
   md.BluePrimary[1] = 2300u;   /* 0.046 */
   md.WhitePoint[0] = 15635u;   /* 0.3127 */
   md.WhitePoint[1] = 16450u;   /* 0.3290 */
   md.MaxMasteringLuminance = 600u;
   md.MinMasteringLuminance = 0u;
   md.MaxContentLightLevel = 600u;
   md.MaxFrameAverageLightLevel = 400u;

   hq3 = sc1->lpVtbl->QueryInterface(sc1, &IID_IDXGISwapChain3, (void **)&sc3);
   hq4 = sc1->lpVtbl->QueryInterface(sc1, &IID_IDXGISwapChain4, (void **)&sc4);
   for (unsigned i = 0u; i < 3u; i++) {
      UINT support = 0u;
      HRESULT hchk = hq3, hset = hq3, hmd = hq4;
      char sup[32];

      if (SUCCEEDED(hq3) && sc3 != NULL) {
         hchk = sc3->lpVtbl->CheckColorSpaceSupport(sc3, css[i], &support);
         if (SUCCEEDED(hchk)) {
            snprintf(sup, sizeof(sup), "0x%x", support);
         } else {
            snprintf(sup, sizeof(sup), "n/a");
         }
         hset = sc3->lpVtbl->SetColorSpace1(sc3, css[i]);
      } else {
         snprintf(sup, sizeof(sup), "n/a");
      }
      if (SUCCEEDED(hq4) && sc4 != NULL) {
         hmd = sc4->lpVtbl->SetHDRMetaData(sc4, DXGI_HDR_METADATA_TYPE_HDR10, (UINT)sizeof(md), &md);
      }
      printf("\n    wsicaps %s color space %u %s CheckColorSpaceSupport=0x%08lx support=%s SetColorSpace1=0x%08lx "
             "SetHDRMetaData=0x%08lx",
             tag, (unsigned)css[i], wsicaps_color_space_name(css[i]), (unsigned long)hchk, sup, (unsigned long)hset,
             (unsigned long)hmd);
   }
   FL_REL(sc4);
   FL_REL(sc3);
}

/* 最小化窗口 1 s 再交 30 帧：Present1 的返回码与统计是否前进（PresentCount 可能在最小化时停住）。
 * 随后还原窗口。 */
static void
wsicaps_minimized(IDXGISwapChain1 *sc1, ID3D11Device *dev, ID3D11DeviceContext *ctx, HWND hwnd, const char *tag)
{
   UINT p0 = 0u, l0 = 0u, p1 = 0u, l1 = 0u;
   HRESULT hg0, hl0, hg1, hl1, hr;
   char what[128];

   wsicaps_counts(sc1, &p0, &l0, &hg0, &hl0);
   ShowWindow(hwnd, SW_MINIMIZE);
   win_pump();
   Sleep(1000);
   hr = wsicaps_frames(sc1, dev, ctx, WSICAPS_BG, WSICAPS_SHORT_FRAMES, NULL);
   wsicaps_counts(sc1, &p1, &l1, &hg1, &hl1);
   snprintf(what, sizeof(what), "%s minimized", tag);
   printf("\n    wsicaps %s Present1=0x%08lx frames=%u", what, (unsigned long)hr, WSICAPS_SHORT_FRAMES);
   if (SUCCEEDED(hg0) && SUCCEEDED(hg1)) {
      printf(" present %u->%u advanced=%d", p0, p1, p1 > p0 ? 1 : 0);
   } else {
      printf(" present=n/a GetFrameStatistics=0x%08lx/0x%08lx", (unsigned long)hg0, (unsigned long)hg1);
   }
   if (SUCCEEDED(hl0) && SUCCEEDED(hl1)) {
      printf(" last %u->%u advanced=%d", l0, l1, l1 > l0 ? 1 : 0);
   } else {
      printf(" last=n/a GetLastPresentCount=0x%08lx/0x%08lx", (unsigned long)hl0, (unsigned long)hl1);
   }
   ShowWindow(hwnd, SW_RESTORE);
   UpdateWindow(hwnd);
   win_pump();
}

/* 用第二个同色窗口完全盖住 1 s 再交 30 帧（Present1 的返回码与统计是否前进，与最小化同一组
 * 读数）。盖的窗口不参与主窗口的"至少显示 1 秒"计时，读完即销毁。 */
static void
wsicaps_occluded(IDXGISwapChain1 *sc1, ID3D11Device *dev, ID3D11DeviceContext *ctx, HWND hwnd, const char *tag)
{
   RECT rc;
   POINT org;
   HWND cover = NULL;
   UINT p0 = 0u, l0 = 0u, p1 = 0u, l1 = 0u;
   HRESULT hg0, hl0, hg1, hl1, hr;
   char what[128];

   memset(&rc, 0, sizeof(rc));
   if (!GetClientRect(hwnd, &rc)) {
      printf("\n    wsicaps %s cover skipped (GetClientRect failed)", tag);
      return;
   }
   org.x = 0;
   org.y = 0;
   ClientToScreen(hwnd, &org);
   cover = wsicaps_make_window("d3d11probe -wsicaps cover", org.x, org.y, (uint32_t)(rc.right - rc.left),
                               (uint32_t)(rc.bottom - rc.top), 0);
   if (cover == NULL) {
      printf("\n    wsicaps %s cover skipped (CreateWindowEx failed, gle=%lu)", tag, (unsigned long)GetLastError());
      return;
   }
   wsicaps_counts(sc1, &p0, &l0, &hg0, &hl0);
   Sleep(1000);
   hr = wsicaps_frames(sc1, dev, ctx, WSICAPS_BG, WSICAPS_SHORT_FRAMES, NULL);
   wsicaps_counts(sc1, &p1, &l1, &hg1, &hl1);
   snprintf(what, sizeof(what), "%s covered", tag);
   printf("\n    wsicaps %s Present1=0x%08lx frames=%u", what, (unsigned long)hr, WSICAPS_SHORT_FRAMES);
   if (SUCCEEDED(hg0) && SUCCEEDED(hg1)) {
      printf(" present %u->%u advanced=%d", p0, p1, p1 > p0 ? 1 : 0);
   } else {
      printf(" present=n/a GetFrameStatistics=0x%08lx/0x%08lx", (unsigned long)hg0, (unsigned long)hg1);
   }
   if (SUCCEEDED(hl0) && SUCCEEDED(hl1)) {
      printf(" last %u->%u advanced=%d", l0, l1, l1 > l0 ? 1 : 0);
   } else {
      printf(" last=n/a GetLastPresentCount=0x%08lx/0x%08lx", (unsigned long)hl0, (unsigned long)hl1);
   }
   ShowWindow(cover, SW_HIDE);
   DestroyWindow(cover);
   win_pump();
}

/* 段 B：三种格式各建一条合成交换链、绑到窗口的 DirectComposition 视觉上，依次调三种色彩空间、
 * 90 帧统计、停止后的 100 ms / DwmFlush 对照、最小化与遮挡两组读数。8 位那条链留着给段 C：
 * 通过 keep_sc1 / keep_visual 交回调用方，其余解绑并释放。 */
static void
wsicaps_segment_b(ID3D11Device *dev, ID3D11DeviceContext *ctx, IDXGIFactory2 *fac2, pdc_device *dcd,
                  pdc_target *dct, HWND hwnd, uint32_t w, uint32_t h, PFN_WSICAPS_DWMFLUSH flush,
                  IDXGISwapChain1 **keep_sc1, pdc_visual **keep_visual)
{
   static const DXGI_FORMAT fmts[3] = { DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R10G10B10A2_UNORM,
                                        DXGI_FORMAT_R16G16B16A16_FLOAT };

   *keep_sc1 = NULL;
   *keep_visual = NULL;
   for (unsigned i = 0u; i < 3u; i++) {
      IDXGISwapChain1 *sc1 = NULL;
      pdc_visual *vis = NULL;
      DXGI_SWAP_CHAIN_DESC1 d1;
      wsicaps_stats st;
      char step[96];
      char tag[80];
      HRESULT hcreate, hbind, hpresent;

      snprintf(step, sizeof(step), "wsicaps B: composition swapchain %s", fsfront_format_name(fmts[i]));
      snprintf(tag, sizeof(tag), "B %s", fsfront_format_name(fmts[i]));
      step_begin(step);

      memset(&d1, 0, sizeof(d1));
      d1.Width = w;
      d1.Height = h;
      d1.Format = fmts[i];
      d1.SampleDesc.Count = 1;
      d1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      d1.BufferCount = 2;
      d1.Scaling = DXGI_SCALING_STRETCH; /* 合成交换链只收 STRETCH */
      d1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
      d1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      hcreate = fac2->lpVtbl->CreateSwapChainForComposition(fac2, (IUnknown *)dev, &d1, NULL, &sc1);
      printf("\n    wsicaps %s swapchain %ux%u buffers=2 flip=FLIP_SEQUENTIAL CreateSwapChainForComposition=0x%08lx",
             tag, w, h, (unsigned long)hcreate);
      if (FAILED(hcreate) || sc1 == NULL) {
         step_fail("CreateSwapChainForComposition failed (recorded, later segments continue)");
         FL_REL(sc1);
         continue;
      }
      hbind = wsicaps_dcomp_bind(dcd, dct, (IUnknown *)sc1, &vis);
      printf("\n    wsicaps %s DirectComposition bind=0x%08lx", tag, (unsigned long)hbind);
      if (FAILED(hbind) || vis == NULL) {
         step_fail("DirectComposition bind failed (recorded, later segments continue)");
         FL_REL(sc1);
         continue;
      }

      wsicaps_color_spaces(sc1, tag);
      wsicaps_stats_clear(&st);
      hpresent = wsicaps_frames(sc1, dev, ctx, WSICAPS_BG, WSICAPS_MAIN_FRAMES, &st);
      printf("\n    wsicaps %s 90-frame last Present1=0x%08lx", tag, (unsigned long)hpresent);
      wsicaps_stats_print(tag, &st);
      wsicaps_stop_compare(sc1, tag, flush);
      wsicaps_minimized(sc1, dev, ctx, hwnd, tag);
      wsicaps_occluded(sc1, dev, ctx, hwnd, tag);
      step_ok();

      if (i == 0u) {
         /* 8 位链留给段 C 的 SetFullscreenState，视觉留在根上 */
         *keep_sc1 = sc1;
         *keep_visual = vis;
      } else {
         wsicaps_dcomp_unbind(dcd, &vis);
         FL_REL(sc1);
         /* 画面回到 8 位链的最后一帧（26,26,31） */
         if (*keep_visual != NULL) {
            const HRESULT hroot = dct->lpVtbl->SetRoot(dct, *keep_visual);
            if (SUCCEEDED(hroot)) {
               dcd->lpVtbl->Commit(dcd);
            }
         }
      }
   }
}

/* 段 C：段 B 的 8 位合成链调 SetFullscreenState(TRUE, 主输出)（合成交换链进全屏按文档应被拒），
 * 打印它、GetFullscreenState 与 GetContainingOutput 的 hr；万一进去了就立刻退出。 */
static void
wsicaps_segment_c(IDXGIAdapter *ad, IDXGISwapChain1 *sc1)
{
   IDXGIOutput *out = NULL;
   BOOL fs = FALSE;
   IDXGIOutput *fs_out = NULL;
   IDXGIOutput *cont = NULL;
   HRESULT hset, hfs, hcont;

   step_begin("wsicaps C: composition swapchain fullscreen");
   if (sc1 == NULL) {
      step_fail("no 8-bit composition swapchain from segment B (segment C not run)");
      return;
   }
   if (ad != NULL) {
      ad->lpVtbl->EnumOutputs(ad, 0, &out); /* 取不到就传 NULL，由运行时按窗口所在输出处理 */
   }
   hset = sc1->lpVtbl->SetFullscreenState(sc1, TRUE, out);
   hfs = sc1->lpVtbl->GetFullscreenState(sc1, &fs, &fs_out);
   hcont = sc1->lpVtbl->GetContainingOutput(sc1, &cont);
   printf("\n    wsicaps C SetFullscreenState(TRUE)=0x%08lx fullscreen=%d GetFullscreenState=0x%08lx "
          "GetContainingOutput=0x%08lx",
          hset, SUCCEEDED(hfs) && fs ? 1 : 0, hfs, hcont);
   if (SUCCEEDED(hset)) {
      const HRESULT hfl = sc1->lpVtbl->SetFullscreenState(sc1, FALSE, NULL);
      printf(" exited=0x%08lx", hfl);
   }
   FL_REL(cont);
   FL_REL(fs_out);
   FL_REL(out);
   step_ok();
}

/* 段 D：窗口交换链，FLIP_DISCARD 与 FLIP_SEQUENTIAL 各一遍。每遍：窗口取得前台与键盘焦点、建链
 * （不带标志）、GetParent 取工厂并 MakeWindowAssociation、交 30 帧、SetFullscreenState(TRUE)、
 * 不调 ResizeBuffers 交一次、ResizeBuffers、交 90 帧、停留不少于 3 s、退全屏、ResizeBuffers、
 * 交 30 帧、释放。两遍之间间隔不少于 3 s。 */
static void
wsicaps_segment_d(ID3D11Device *dev, ID3D11DeviceContext *ctx, IDXGIFactory2 *fac2, IDXGIAdapter *ad, HWND hwnd,
                  uint32_t w, uint32_t h, PFN_WSICAPS_DWMFLUSH flush)
{
   static const DXGI_SWAP_EFFECT effects[2] = { DXGI_SWAP_EFFECT_FLIP_DISCARD, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL };
   static const char *const names[2] = { "flip-discard", "flip-sequential" };

   for (int pass = 0; pass < 2; pass++) {
      IDXGISwapChain1 *sc1 = NULL;
      IDXGIFactory *sfc_fac = NULL;
      IDXGIOutput *out = NULL;
      DXGI_SWAP_CHAIN_DESC1 d1;
      wsicaps_stats st;
      LARGE_INTEGER t0, t0b;
      char step[96];
      char tag[64];
      HRESULT hcreate, hassoc, hfs, hrsz, hpres;
      BOOL fs = FALSE;
      IDXGIOutput *fs_out = NULL;

      snprintf(step, sizeof(step), "wsicaps D: window swapchain %s", names[pass]);
      snprintf(tag, sizeof(tag), "D %s", names[pass]);
      step_begin(step);

      /* 全屏切换要求窗口在前台并有键盘焦点（DXGI 文档），先把这几项写出来 */
      SetForegroundWindow(hwnd);
      BringWindowToTop(hwnd);
      SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
      SetFocus(hwnd);
      win_pump();

      memset(&d1, 0, sizeof(d1));
      d1.Width = w;
      d1.Height = h;
      d1.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      d1.SampleDesc.Count = 1;
      d1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      d1.BufferCount = 2;
      d1.Scaling = DXGI_SCALING_STRETCH;
      d1.SwapEffect = effects[pass];
      d1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      d1.Flags = 0; /* 不带标志，与要核对的窗口链一致 */
      hcreate = fac2->lpVtbl->CreateSwapChainForHwnd(fac2, (IUnknown *)dev, hwnd, &d1, NULL, NULL, &sc1);
      printf("\n    wsicaps D %s foreground=%d focus=%d CreateSwapChainForHwnd=0x%08lx buffers=2 "
             "format=B8G8R8A8_UNORM flags=0",
             names[pass], GetForegroundWindow() == hwnd ? 1 : 0, GetFocus() == hwnd ? 1 : 0, (unsigned long)hcreate);
      if (FAILED(hcreate) || sc1 == NULL) {
         step_fail("CreateSwapChainForHwnd failed (recorded, later segments continue)");
         FL_REL(sc1);
         continue;
      }
      hassoc = sc1->lpVtbl->GetParent(sc1, &IID_IDXGIFactory, (void **)&sfc_fac);
      if (SUCCEEDED(hassoc) && sfc_fac != NULL) {
         hassoc = sfc_fac->lpVtbl->MakeWindowAssociation(sfc_fac, hwnd,
                                                         DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
      }
      printf("\n    wsicaps D %s MakeWindowAssociation(NO_WINDOW_CHANGES|NO_ALT_ENTER)=0x%08lx", names[pass],
             (unsigned long)hassoc);
      FL_REL(sfc_fac);
      step_ok();

      step_begin("wsicaps D: windowed frames");
      wsicaps_stats_clear(&st);
      hpres = wsicaps_frames(sc1, dev, ctx, WSICAPS_BG, WSICAPS_SHORT_FRAMES, &st);
      printf("\n    wsicaps %s windowed last Present1=0x%08lx", tag, (unsigned long)hpres);
      wsicaps_stats_print(tag, &st);
      step_ok();

      step_begin("wsicaps D: SetFullscreenState(TRUE)");
      if (ad != NULL) {
         ad->lpVtbl->EnumOutputs(ad, 0, &out);
      }
      QueryPerformanceCounter(&t0);
      hfs = sc1->lpVtbl->SetFullscreenState(sc1, TRUE, out);
      QueryPerformanceCounter(&t0b);
      printf("\n    wsicaps %s SetFullscreenState(TRUE)=0x%08lx took=%.1f ms", tag, (unsigned long)hfs,
             (double)(t0b.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart);
      {
         const HRESULT hget = sc1->lpVtbl->GetFullscreenState(sc1, &fs, &fs_out);
         printf(" GetFullscreenState=0x%08lx fullscreen=%d", (unsigned long)hget, SUCCEEDED(hget) && fs ? 1 : 0);
         FL_REL(fs_out);
      }
      step_ok();

      /* 翻转模型在切换之后必须 ResizeBuffers，否则下一次 Present1 被拒（DXGI 文档） */
      step_begin("wsicaps D: Present1 without ResizeBuffers");
      hpres = wsicaps_frames(sc1, dev, ctx, WSICAPS_BG, 1u, NULL);
      printf("\n    wsicaps %s one Present1 before ResizeBuffers=0x%08lx", tag, (unsigned long)hpres);
      step_ok();

      step_begin("wsicaps D: ResizeBuffers");
      hrsz = sc1->lpVtbl->ResizeBuffers(sc1, 0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
      printf("\n    wsicaps %s ResizeBuffers(0,0,0,UNKNOWN,0)=0x%08lx", tag, (unsigned long)hrsz);
      step_ok();

      step_begin("wsicaps D: fullscreen frames");
      wsicaps_stats_clear(&st);
      hpres = wsicaps_frames(sc1, dev, ctx, WSICAPS_BG, WSICAPS_MAIN_FRAMES, &st);
      printf("\n    wsicaps %s fullscreen last Present1=0x%08lx", tag, (unsigned long)hpres);
      wsicaps_stats_print(tag, &st);
      step_ok();

      step_begin("wsicaps D: fullscreen stop comparison");
      wsicaps_hold_from(t0, WSICAPS_FS_HOLD_MS);
      wsicaps_stop_compare(sc1, tag, flush);
      step_ok();

      step_begin("wsicaps D: SetFullscreenState(FALSE)");
      hfs = sc1->lpVtbl->SetFullscreenState(sc1, FALSE, NULL);
      {
         const HRESULT hget = sc1->lpVtbl->GetFullscreenState(sc1, &fs, &fs_out);
         printf("\n    wsicaps %s SetFullscreenState(FALSE)=0x%08lx GetFullscreenState=0x%08lx fullscreen=%d", tag,
                (unsigned long)hfs, (unsigned long)hget, SUCCEEDED(hget) && fs ? 1 : 0);
         FL_REL(fs_out);
      }
      step_ok();

      step_begin("wsicaps D: exit frames");
      hrsz = sc1->lpVtbl->ResizeBuffers(sc1, 0, 0, 0, DXGI_FORMAT_UNKNOWN, 0);
      printf("\n    wsicaps %s ResizeBuffers(0,0,0,UNKNOWN,0)=0x%08lx", tag, (unsigned long)hrsz);
      wsicaps_stats_clear(&st);
      hpres = wsicaps_frames(sc1, dev, ctx, WSICAPS_BG, WSICAPS_SHORT_FRAMES, &st);
      printf("\n    wsicaps %s after exit last Present1=0x%08lx", tag, (unsigned long)hpres);
      wsicaps_stats_print(tag, &st);
      step_ok();

      step_begin("wsicaps D: release and gap");
      FL_REL(sc1);
      FL_REL(out);
      ctx->lpVtbl->ClearState(ctx);
      ctx->lpVtbl->Flush(ctx);
      printf("\n    wsicaps %s released; next pass in %u ms", tag, WSICAPS_PASS_GAP_MS);
      wsicaps_pump_sleep(WSICAPS_PASS_GAP_MS);
      step_ok();
   }
}

/* 段 E：同一个窗口上，合成链与窗口链的内容归属。先绑合成链（30,30,36）并交 30 帧；再叠一条窗口链
 * （26,26,31）并交 30 帧；解除视觉之后画面属于窗口链；释放窗口链后立即再建一条（第一种重建）、
 * ClearState 加 Flush 之后再建一条（第二种重建）；最后重新绑合成链并交 30 帧。每次切换停留
 * 不少于 2 s，截图上 26,26,31 与 30,30,36 可以区分画面属于谁。返回 1 = 段执行到末尾，0 = 建链失败没有执行。 */
static int
wsicaps_segment_e(ID3D11Device *dev, ID3D11DeviceContext *ctx, IDXGIFactory2 *fac2, pdc_device *dcd,
                  pdc_target *dct, HWND hwnd, uint32_t w, uint32_t h)
{
   IDXGISwapChain1 *csc = NULL;
   pdc_visual *cvis = NULL;
   wsicaps_stats st;
   DXGI_SWAP_CHAIN_DESC1 d1;
   HRESULT hcreate, hset, hroot, hcommit, hpres;

   step_begin("wsicaps E: composition chain bound to the window");
   memset(&d1, 0, sizeof(d1));
   d1.Width = w;
   d1.Height = h;
   d1.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   d1.SampleDesc.Count = 1;
   d1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
   d1.BufferCount = 2;
   d1.Scaling = DXGI_SCALING_STRETCH;
   d1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
   d1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
   hcreate = fac2->lpVtbl->CreateSwapChainForComposition(fac2, (IUnknown *)dev, &d1, NULL, &csc);
   printf("\n    wsicaps E composition swapchain CreateSwapChainForComposition=0x%08lx", (unsigned long)hcreate);
   if (FAILED(hcreate) || csc == NULL) {
      step_fail("CreateSwapChainForComposition failed (segment E not run)");
      FL_REL(csc);
      return 0;
   }
   {
      const HRESULT hbind = wsicaps_dcomp_bind(dcd, dct, (IUnknown *)csc, &cvis);
      printf("\n    wsicaps E DirectComposition bind=0x%08lx", (unsigned long)hbind);
      if (FAILED(hbind) || cvis == NULL) {
         step_fail("DirectComposition bind failed (segment E not run)");
         FL_REL(csc);
         return 0;
      }
   }
   wsicaps_stats_clear(&st);
   hpres = wsicaps_frames(csc, dev, ctx, WSICAPS_BG_E, WSICAPS_SHORT_FRAMES, &st);
   printf("\n    wsicaps E composition only last Present1=0x%08lx", (unsigned long)hpres);
   wsicaps_stats_print("E composition-only", &st);
   step_ok();
   wsicaps_pump_sleep(WSICAPS_E_HOLD_MS);

   step_begin("wsicaps E: window chains over the bound visual");
   for (int round = 0; round < 3; round++) {
      IDXGISwapChain1 *wsc = NULL;
      const char *what = round == 0 ? "over the bound visual"
                        : round == 1 ? "immediate rebuild"
                                     : "rebuild after ClearState+Flush";

      if (round == 2) {
         /* 第二种重建：先 ClearState 加 Flush。同一窗口同时只能有一条翻转模型链，DXGI 文档要求
          * 重建之前把上一批交换链的销毁真正推到运行时，不等运行库的延迟销毁。 */
         ctx->lpVtbl->ClearState(ctx);
         ctx->lpVtbl->Flush(ctx);
      }
      memset(&d1, 0, sizeof(d1));
      d1.Width = w;
      d1.Height = h;
      d1.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      d1.SampleDesc.Count = 1;
      d1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      d1.BufferCount = 2;
      d1.Scaling = DXGI_SCALING_STRETCH;
      d1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
      d1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      hcreate = fac2->lpVtbl->CreateSwapChainForHwnd(fac2, (IUnknown *)dev, hwnd, &d1, NULL, NULL, &wsc);
      printf("\n    wsicaps E window chain round %d/3 (%s) CreateSwapChainForHwnd=0x%08lx", round + 1, what,
             (unsigned long)hcreate);
      if (FAILED(hcreate) || wsc == NULL) {
         FL_REL(wsc);
         continue;
      }
      if (round == 0) {
         /* 窗口链在视觉下面：画面仍属于合成链（30,30,36）。交 30 帧再解除视觉，画面换成窗口链的
          * 26,26,31，各自停留不少于 2 s 供截图 */
         wsicaps_stats_clear(&st);
         hpres = wsicaps_frames(wsc, dev, ctx, WSICAPS_BG, WSICAPS_SHORT_FRAMES, &st);
         printf("\n    wsicaps E window chain under the visual last Present1=0x%08lx", (unsigned long)hpres);
         wsicaps_stats_print("E window-under-visual", &st);
         wsicaps_pump_sleep(WSICAPS_E_HOLD_MS);
         hset = cvis->lpVtbl->SetContent(cvis, NULL);
         hcommit = SUCCEEDED(hset) ? dcd->lpVtbl->Commit(dcd) : hset;
         printf("\n    wsicaps E visual SetContent(NULL)=0x%08lx Commit=0x%08lx", (unsigned long)hset,
                (unsigned long)hcommit);
         wsicaps_pump_sleep(WSICAPS_E_HOLD_MS);
      }
      FL_REL(wsc);
   }
   wsicaps_pump_sleep(WSICAPS_E_HOLD_MS);
   step_ok();

   step_begin("wsicaps E: composition chain rebound");
   hset = cvis->lpVtbl->SetContent(cvis, (IUnknown *)csc);
   hroot = SUCCEEDED(hset) ? dct->lpVtbl->SetRoot(dct, cvis) : hset;
   hcommit = SUCCEEDED(hroot) ? dcd->lpVtbl->Commit(dcd) : hroot;
   printf("\n    wsicaps E rebind SetContent=0x%08lx SetRoot=0x%08lx Commit=0x%08lx", (unsigned long)hset,
          (unsigned long)hroot, (unsigned long)hcommit);
   wsicaps_stats_clear(&st);
   hpres = wsicaps_frames(csc, dev, ctx, WSICAPS_BG_E, WSICAPS_SHORT_FRAMES, &st);
   printf("\n    wsicaps E composition rebound last Present1=0x%08lx", (unsigned long)hpres);
   wsicaps_stats_print("E composition-rebound", &st);
   step_ok();
   wsicaps_pump_sleep(WSICAPS_E_HOLD_MS);

   wsicaps_dcomp_unbind(dcd, &cvis);
   FL_REL(csc);
   return 1;
}

/* -wsicaps：五段取证。窗口从段 B 起出现（段 A 不开窗口），整段同一种深灰；段 D 另开一个盖满
 * 主显示器的窗口，用完销毁。各段的失败只记 hr，末行 TEST 只按"五段都执行完"判。 */
static void
run_wsicaps(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   HWND hwnd = NULL;
   HWND fs_hwnd = NULL;
   HBRUSH brush = NULL;
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   IDXGIFactory2 *fac2 = NULL;
   HMODULE dm = NULL;
   PFN_WSICAPS_DWMFLUSH flush = NULL;
   pdc_device *dcd = NULL;
   pdc_target *dct = NULL;
   IDXGISwapChain1 *keep_sc1 = NULL;
   pdc_visual *keep_vis = NULL;
   mpo_monitor_list mons;
   uint32_t w = g_wsicaps_w, h = g_wsicaps_h;
   LONG mx = 0, my = 0, mon_w = 0, mon_h = 0;
   LONG mox = 0, moy = 0; /* 主显示器原点：段 D 的窗口按它盖满显示器，小窗口居中时不动它 */
   int mon_idx = -1;
   int done_a = 0, done_b = 0, done_c = 0, done_d = 0, done_e = 0;
   HRESULT hr;

   memset(&mons, 0, sizeof(mons));

   /* 建窗口之前设 DPI 感知：缩放不是 100% 时显示器矩形是逻辑尺寸，窗口与交换链会被拉伸 */
   {
      DWORD gle = 0;
      const int lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 2) {
         printf("    wsicaps dpi per-monitor aware (DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)\n");
      } else if (lvl == 1) {
         printf("    wsicaps dpi system aware (SetProcessDPIAware fallback)\n");
      } else {
         printf("    wsicaps dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }

   /* 设备 → 适配器 → 工厂 1、2；dcomp.dll 与 DwmFlush 运行时取（导入表白名单里没有 dcomp） */
   step_begin("wsicaps: adapter and factories");
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (SUCCEEDED(hr) && fac != NULL) {
      hr = fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory2, (void **)&fac2);
   }
   dm = LoadLibraryA("dcomp.dll");
   flush = dm ? (PFN_WSICAPS_DWMFLUSH)(void *)(uintptr_t)GetProcAddress(dm, "DwmFlush") : NULL;
   if (flush == NULL) {
      HMODULE m = LoadLibraryA("dwmapi.dll");
      flush = m ? (PFN_WSICAPS_DWMFLUSH)(void *)(uintptr_t)GetProcAddress(m, "DwmFlush") : NULL;
   }
   printf("\n    wsicaps factories QueryInterface(IDXGIFactory2)=0x%08lx dcomp=%s dwmflush=%s", (unsigned long)hr,
          dm != NULL ? "yes" : "no", flush != NULL ? "yes" : "no");
   if (FAILED(hr) || fac2 == NULL) {
      step_fail("device adapter / IDXGIFactory2 unavailable (segments B..E will record it)");
   } else {
      step_ok();
   }

   /* 显示器列表：窗口放在主显示器正中（段 D 的窗口盖满主显示器） */
   EnumDisplayMonitors(NULL, NULL, mpo_monitor_cb, (LPARAM)&mons);
   for (unsigned i = 0u; i < mons.n; i++) {
      printf("\n    wsicaps monitor[%u] %ldx%ld at (%ld,%ld) primary=%d", i + 1,
             (long)(mons.m[i].rc.right - mons.m[i].rc.left), (long)(mons.m[i].rc.bottom - mons.m[i].rc.top),
             (long)mons.m[i].rc.left, (long)mons.m[i].rc.top, mons.m[i].primary);
   }
   if (mons.n > 0u) {
      for (unsigned i = 0u; i < mons.n; i++) {
         if (mons.m[i].primary) {
            mon_idx = (int)i;
            break;
         }
      }
      if (mon_idx < 0) {
         mon_idx = 0;
      }
      mon_w = mons.m[mon_idx].rc.right - mons.m[mon_idx].rc.left;
      mon_h = mons.m[mon_idx].rc.bottom - mons.m[mon_idx].rc.top;
      mx = mons.m[mon_idx].rc.left;
      my = mons.m[mon_idx].rc.top;
      mox = mx;
      moy = my;
   } else {
      printf("\n    wsicaps monitor list empty (EnumDisplayMonitors found nothing)");
      mon_w = (LONG)GetSystemMetrics(SM_CXSCREEN);
      mon_h = (LONG)GetSystemMetrics(SM_CYSCREEN);
   }

   /* 段 A（不开窗口） */
   wsicaps_segment_a(dev, ad);
   done_a = 1;

   /* 段 B 起要窗口：深灰背景刷的窗口类、置顶无边框窗口 */
   brush = CreateSolidBrush(RGB(26, 26, 31));
   {
      WNDCLASSEXA wc;
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = GetModuleHandleA(NULL);
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = brush;
      wc.lpszClassName = "d3d11probe-wsicaps";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
   }
   /* 窗口放在主显示器正中；mox/moy 是显示器原点，段 D 的窗口按它盖满显示器 */
   if (w != 0u && h != 0u && mon_w > (LONG)w && mon_h > (LONG)h) {
      mx += (mon_w - (LONG)w) / 2;
      my += (mon_h - (LONG)h) / 2;
   }
   step_begin("wsicaps: window and DirectComposition target");
   hwnd = wsicaps_make_window("d3d11probe -wsicaps", mx, my, w, h, 1);
   if (hwnd == NULL) {
      step_fail("CreateWindowEx failed (segments B..E not run)");
      goto out;
   }
   printf("\n    wsicaps window %ux%u at (%ld,%ld)", w, h, (long)mx, (long)my);
   if (dxdev != NULL && dm != NULL) {
      PFN_PDC_CREATEDEVICE create =
         (PFN_PDC_CREATEDEVICE)(void *)(uintptr_t)GetProcAddress(dm, "DCompositionCreateDevice");
      hr = create != NULL ? create(dxdev, &PDC_IID_IDCompositionDevice, (void **)&dcd)
                          : HRESULT_FROM_WIN32(ERROR_PROC_NOT_FOUND);
      if (SUCCEEDED(hr) && dcd != NULL) {
         hr = dcd->lpVtbl->CreateTargetForHwnd(dcd, hwnd, TRUE, &dct);
      }
   } else {
      hr = E_NOINTERFACE;
   }
   printf("\n    wsicaps DirectComposition device/target=0x%08lx device=%s target=%s", (unsigned long)hr,
          dcd != NULL ? "yes" : "no", dct != NULL ? "yes" : "no");
   if (fac2 == NULL || dcd == NULL || dct == NULL) {
      step_fail("factory2 / DirectComposition device or target unavailable (segments B..E not run)");
      goto out;
   }
   step_ok();

   /* 段 B（含段 C 用的 8 位合成链） */
   wsicaps_segment_b(dev, ctx, fac2, dcd, dct, hwnd, w, h, flush, &keep_sc1, &keep_vis);
   done_b = 1;

   /* 段 C */
   wsicaps_segment_c(ad, keep_sc1);
   done_c = (keep_sc1 != NULL) ? 1 : 0;

   /* 段 D：另开一个盖满主显示器的窗口 */
   wsicaps_dcomp_unbind(dcd, &keep_vis);
   FL_REL(keep_sc1);
   step_begin("wsicaps D: fullscreen-sized window");
   if (mon_w <= 0 || mon_h <= 0) {
      step_fail("primary monitor reports an empty rectangle (segment D not run)");
   } else {
      fs_hwnd = wsicaps_make_window("d3d11probe -wsicaps fullscreen", mox, moy, (uint32_t)mon_w,
                                    (uint32_t)mon_h, 0);
      if (fs_hwnd == NULL) {
         step_fail("CreateWindowEx failed (segment D not run)");
      } else {
         printf("\n    wsicaps D window %ldx%ld at (%ld,%ld) covers the primary monitor", mon_w, mon_h, (long)mox,
                (long)moy);
         step_ok();
         wsicaps_segment_d(dev, ctx, fac2, ad, fs_hwnd, (uint32_t)mon_w, (uint32_t)mon_h, flush);
         done_d = 1;
         ShowWindow(fs_hwnd, SW_HIDE);
         win_pump();
         DestroyWindow(fs_hwnd);
         fs_hwnd = NULL;
         win_pump();
      }
   }

   /* 段 E：回到 480x270 的窗口 */
   step_begin("wsicaps E: back to the small window");
   win_pump();
   step_ok();
   done_e = wsicaps_segment_e(dev, ctx, fac2, dcd, dct, hwnd, w, h);

out:
   /* 收尾：先解除视觉再放链与 DirectComposition 对象，最后隐藏并销毁窗口 */
   wsicaps_dcomp_unbind(dcd, &keep_vis);
   FL_REL(keep_sc1);
   FL_REL(dct);
   FL_REL(dcd);
   if (fs_hwnd != NULL) {
      ShowWindow(fs_hwnd, SW_HIDE);
      win_pump();
      DestroyWindow(fs_hwnd);
      win_pump();
   }
   if (hwnd != NULL) {
      win_retire(hwnd); /* 至少显示 1 秒，先隐藏再释放交换链：窗口不退回白底 */
      DestroyWindow(hwnd);
      win_pump();
   }
   if (dm != NULL) {
      FreeLibrary(dm);
   }
   FL_REL(fac2);
   FL_REL(fac);
   FL_REL(ad);
   FL_REL(dxdev);
   if (brush != NULL) {
      DeleteObject(brush); /* 窗口都已销毁；类留到进程退出 */
   }
   printf("\n    wsicaps segments A=%d B=%d C=%d D=%d E=%d\n", done_a, done_b, done_c, done_d, done_e);
   count(done_a && done_b && done_c && done_d && done_e, "wsicaps");
}

/* ---- -longwin：长时窗口，设备移除后重建设备与交换链 ---------------------------------------------------------
 * 画面与 -window 同构：置顶窗口在 (64,64)，出现时深灰，缺省 256x256（-winsize 可改）；固定深灰底 + 左上 1/4
 * 视口里一个固定青绿三角，每帧画同一幅、Present(1,0)、Sleep(16) 泵消息，运行够给定墙钟秒数。画面静止，
 * 不渐变、不按帧换色（P0 防闪烁规则，见 docs/testing/display-safety.md）。
 * 用途：原地升级驱动时长时间开着窗口；设备被移除或复位后释放全部对象，用同一适配器按原特性级别重建再继续。
 * 判据 longwin：重建都成功、最后一帧成功。 */

#define LONGWIN_MAX_SECONDS 86400u
#define LONGWIN_TAIL_MS 15000.0 /* 时间到之后再等多久收尾：重建后一帧都交不出去时按失败收，不无限重试 */
#define LONGWIN_REBUILD_RETRY_MS 250u
#define LONGWIN_REBUILD_TIMEOUT_MS 15000u
#define LONGWIN_BG_R 0.10f /* 固定底色 0.10,0.10,0.12，显示值约 26,26,31 */
#define LONGWIN_BG_G 0.10f
#define LONGWIN_BG_B 0.12f
#define LONGWIN_TRI_R 0.00f /* 固定三角色 0.00,0.80,0.70，显示值约 0,204,179 */
#define LONGWIN_TRI_G 0.80f
#define LONGWIN_TRI_B 0.70f

typedef struct {
   IDXGISwapChain *sc;
   ID3D11Texture2D *bb;
   ID3D11RenderTargetView *rtv;
   kit_t k;
   int kit; /* 1 = kit_ready 完成，kit_free 要放 */
} longwin_target;

/* 在当前设备上建 BitBlt 模型交换链、后备缓冲与 RTV（同 run_window）。失败返回 0，*what / *hr 写哪一步与
 * 返回值；窗口由调用方开，这里不碰。 */
static int
longwin_build(longwin_target *t, ID3D11Device *dev, HWND hwnd, const char **what, HRESULT *hr)
{
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;

   memset(t, 0, sizeof(*t));
   *what = "QueryInterface(IDXGIDevice)";
   *hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(*hr) && dxdev != NULL) {
      *what = "IDXGIDevice::GetAdapter";
      *hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(*hr) && ad != NULL) {
      *what = "IDXGIAdapter::GetParent(IDXGIFactory)";
      *hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (SUCCEEDED(*hr) && fac != NULL) {
      DXGI_SWAP_CHAIN_DESC sd;
      memset(&sd, 0, sizeof(sd));
      sd.BufferDesc.Width = g_win_w;
      sd.BufferDesc.Height = g_win_h;
      sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      sd.SampleDesc.Count = 1;
      sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      sd.BufferCount = 2;
      sd.OutputWindow = hwnd;
      sd.Windowed = TRUE;
      sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
      *what = "CreateSwapChain (Blt model, 2 buffers, DISCARD)";
      *hr = fac->lpVtbl->CreateSwapChain(fac, (IUnknown *)dev, &sd, &t->sc);
   }
   if (SUCCEEDED(*hr) && t->sc != NULL) {
      *what = "GetBuffer(0)";
      *hr = t->sc->lpVtbl->GetBuffer(t->sc, 0, &IID_ID3D11Texture2D, (void **)&t->bb);
   }
   if (SUCCEEDED(*hr) && t->bb != NULL) {
      *what = "CreateRenderTargetView (back buffer)";
      *hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)t->bb, NULL, &t->rtv);
   }
   if (fac != NULL) {
      fac->lpVtbl->Release(fac);
   }
   if (ad != NULL) {
      ad->lpVtbl->Release(ad);
   }
   if (dxdev != NULL) {
      dxdev->lpVtbl->Release(dxdev);
   }
   if (FAILED(*hr) || t->sc == NULL || t->rtv == NULL) {
      if (SUCCEEDED(*hr)) {
         *hr = E_FAIL; /* 某步返回成功却没给对象，按失败记，避免把空对象当已建好 */
      }
      return 0;
   }
   return 1;
}

/* 释放交换链这一组。顺序与 run_window 收尾一致：RTV、后备缓冲、交换链，再 kit */
static void
longwin_free(longwin_target *t)
{
#define LW_REL(o) do { if ((o) != NULL) { (o)->lpVtbl->Release(o); (o) = NULL; } } while (0)
   LW_REL(t->rtv);
   LW_REL(t->bb);
   LW_REL(t->sc);
   if (t->kit) {
      kit_free(&t->k);
      t->kit = 0;
   }
#undef LW_REL
}

/* 仅认设备真的没了或复位了：Present 有时给别的失败码，GetDeviceRemovedReason 仍是 S_OK */
static int
longwin_device_gone(HRESULT hr)
{
   return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET;
}

/* 画一帧静止画面并 Present(1,0)。返回 Present 的 HRESULT；失败时 *call 写是哪个调用。 */
static HRESULT
longwin_frame(longwin_target *t, ID3D11DeviceContext *ctx, const char **call)
{
   const float bg[4] = { LONGWIN_BG_R, LONGWIN_BG_G, LONGWIN_BG_B, 1.0f };
   const float tri[3] = { LONGWIN_TRI_R, LONGWIN_TRI_G, LONGWIN_TRI_B };
   D3D11_MAPPED_SUBRESOURCE m;
   D3D11_VIEWPORT vp;
   HRESULT hr;

   /* 常量缓冲的 Map 自己写，保留 HRESULT（cb_write 只回 0/1，设备移除时查不到是哪一步的哪个返回值） */
   *call = "Map (constant buffer, WRITE_DISCARD)";
   memset(&m, 0, sizeof(m));
   hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)t->k.cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
   if (FAILED(hr) || m.pData == NULL) {
      return FAILED(hr) ? hr : E_FAIL;
   }
   {
      float *f = (float *)m.pData;
      f[0] = tri[0];
      f[1] = tri[1];
      f[2] = tri[2];
      f[3] = 1.0f;
      ((uint32_t *)m.pData)[4] = 0;
   }
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)t->k.cb, 0);

   vp.TopLeftX = 0.0f;
   vp.TopLeftY = 0.0f;
   vp.Width = (float)(g_win_w / 2);
   vp.Height = (float)(g_win_h / 2);
   vp.MinDepth = 0.0f;
   vp.MaxDepth = 1.0f;
   ctx->lpVtbl->ClearRenderTargetView(ctx, t->rtv, bg);
   ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &t->rtv, NULL);
   ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
   ctx->lpVtbl->RSSetState(ctx, t->k.rs);
   ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
   ctx->lpVtbl->IASetInputLayout(ctx, NULL);
   ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 0, NULL, NULL, NULL);
   ctx->lpVtbl->VSSetShader(ctx, t->k.vs_full, NULL, 0);
   ctx->lpVtbl->PSSetShader(ctx, t->k.ps_color, NULL, 0);
   ctx->lpVtbl->PSSetConstantBuffers(ctx, 0, 1, &t->k.cb);
   ctx->lpVtbl->Draw(ctx, 3, 0);
   *call = "Present(1,0)";
   return t->sc->lpVtbl->Present(t->sc, 1, 0);
}

/* 单次重建：重新枚举适配器，不依赖移除前的 LUID。 */
static int
longwin_rebuild_attempt(D3D_FEATURE_LEVEL fl, longwin_target *t, HWND hwnd, ID3D11Device **pdev,
                        ID3D11DeviceContext **pctx, unsigned long long rebuild_no, unsigned attempt)
{
   IDXGIFactory1 *factory = NULL;
   IDXGIAdapter1 *ad = NULL;
   ID3D11Device *nd = NULL;
   ID3D11DeviceContext *nc = NULL;
   D3D_FEATURE_LEVEL got = 0;
   const char *what = "CreateDXGIFactory1";
   HRESULT hr = S_OK;
   char device_step[64];
   int kit_started = 0;

   memset(t, 0, sizeof(*t));
   step_begin("longwin: rebuild device");
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr) || factory == NULL) {
      if (SUCCEEDED(hr)) {
         hr = E_FAIL;
      }
      goto failed;
   }

   /* 重建时也按公共规则找适配器（不再只按名字）：先把适配器全列出来，
    * 查适配器类型，再按 tests\common\adapterpick.h 的规则挑（排除间接显示设备与不支持
    * 渲染的，名字含 RK3588 且 VendorId=0x50434b52 的候选里取序号最小的）。 */
   {
      IDXGIAdapter1 *cands[ADPICK_MAX_ADAPTERS];
      pick_adapter picks[ADPICK_MAX_ADAPTERS];
      int n_pick = 0;
      int k;
      for (UINT i = 0; i < ADPICK_MAX_ADAPTERS; ++i) {
         IDXGIAdapter1 *candidate = NULL;
         DXGI_ADAPTER_DESC1 desc;
         char name[160];

         what = "IDXGIFactory1::EnumAdapters1";
         hr = factory->lpVtbl->EnumAdapters1(factory, i, &candidate);
         if (hr == DXGI_ERROR_NOT_FOUND) {
            break;
         }
         if (FAILED(hr) || candidate == NULL) {
            if (SUCCEEDED(hr)) {
               hr = E_FAIL;
            }
            goto failed;
         }

         memset(&desc, 0, sizeof(desc));
         what = "IDXGIAdapter1::GetDesc1";
         hr = candidate->lpVtbl->GetDesc1(candidate, &desc);
         if (FAILED(hr)) {
            candidate->lpVtbl->Release(candidate);
            goto failed;
         }
         wdesc_to_utf8(desc.Description, name, sizeof(name));
         cands[n_pick] = candidate;
         memset(&picks[n_pick], 0, sizeof(picks[0]));
         snprintf(picks[n_pick].desc, sizeof(picks[0].desc), "%s", name);
         picks[n_pick].vendor = desc.VendorId;
         picks[n_pick].luid_high = (UINT)desc.AdapterLuid.HighPart;
         picks[n_pick].luid_low = (UINT)desc.AdapterLuid.LowPart;
         {
            const ULONG st_type = pick_adapter_type(desc.AdapterLuid, &picks[n_pick].type_bits);
            picks[n_pick].type_ok = (st_type == 0);
            picks[n_pick].type_status = st_type;
         }
         ++n_pick;
      }
      {
         const int sel = pick_select_adapter(picks, n_pick);
         if (sel < 0) {
            what = "find RK3588 adapter (adapter type + name rules)";
            hr = E_FAIL;
            for (k = 0; k < n_pick; ++k) {
               cands[k]->lpVtbl->Release(cands[k]);
            }
            goto failed;
         }
         ad = cands[sel];
         for (k = 0; k < n_pick; ++k) {
            if (k != sel) {
               cands[k]->lpVtbl->Release(cands[k]);
            }
         }
         hr = S_OK;
      }
   }

   snprintf(device_step, sizeof(device_step), "D3D11CreateDevice (FL %s)", fl_name(fl));
   what = device_step;
   hr = probe_create_device(ad, 0, &fl, 1, &nd, &got, &nc);
   if (FAILED(hr) || nd == NULL || nc == NULL) {
      if (SUCCEEDED(hr)) {
         hr = E_FAIL;
      }
      goto failed;
   }
   ad->lpVtbl->Release(ad);
   ad = NULL;
   factory->lpVtbl->Release(factory);
   factory = NULL;
   step_ok();

   step_begin("longwin: rebuild swapchain");
   if (!longwin_build(t, nd, hwnd, &what, &hr)) {
      goto failed;
   }
   step_ok();

   kit_started = 1;
   if (kit_ready_hr(&t->k, nd, nc, &hr) <= 0) {
      /* kit_ready 开头已 memset；失败时部分建成的对象也要放掉，否则重建失败会泄漏 */
      what = "draw kit (rt/cb/shaders)";
      goto failed;
   }
   t->kit = 1;
   *pdev = nd;
   *pctx = nc;
   return 1;

failed:
   if (SUCCEEDED(hr)) {
      hr = E_FAIL;
   }
   if (kit_started) {
      kit_free(&t->k);
   }
   longwin_free(t);
   memset(t, 0, sizeof(*t));
   if (ad != NULL) {
      ad->lpVtbl->Release(ad);
   }
   if (factory != NULL) {
      factory->lpVtbl->Release(factory);
   }
   if (nc != NULL) {
      nc->lpVtbl->Release(nc);
   }
   if (nd != NULL) {
      nd->lpVtbl->Release(nd);
   }
   {
      char msg[192];
      snprintf(msg, sizeof(msg), "rebuild: %s failed, hr=0x%08lx", what, (unsigned long)hr);
      step_fail(msg);
   }
   printf("    longwin rebuild %llu attempt %u: %s hr=0x%08lx\n", rebuild_no, attempt, what,
          (unsigned long)hr);
   fflush(stdout);
   return 0;
}

/* 移除后先放旧子对象与设备，再按间隔重试到时限；每次失败都带步骤与 HRESULT。 */
static int
longwin_rebuild(D3D_FEATURE_LEVEL fl, longwin_target *t, HWND hwnd, ID3D11Device **pdev,
                ID3D11DeviceContext **pctx, unsigned long long rebuild_no)
{
   DWORD start;
   unsigned attempt = 1;

   longwin_free(t);
   if (*pctx != NULL) {
      (*pctx)->lpVtbl->Release(*pctx);
      *pctx = NULL;
   }
   if (*pdev != NULL) {
      (*pdev)->lpVtbl->Release(*pdev);
      *pdev = NULL;
   }
   memset(t, 0, sizeof(*t));
   start = GetTickCount();

   for (;;) {
      const DWORD elapsed = GetTickCount() - start;
      if (elapsed >= LONGWIN_REBUILD_TIMEOUT_MS) {
         return 0;
      }
      if (longwin_rebuild_attempt(fl, t, hwnd, pdev, pctx, rebuild_no, attempt)) {
         return 1;
      }
      {
         const DWORD used = GetTickCount() - start;
         DWORD wait_ms;
         if (used >= LONGWIN_REBUILD_TIMEOUT_MS) {
            return 0;
         }
         wait_ms = LONGWIN_REBUILD_TIMEOUT_MS - used;
         if (wait_ms > LONGWIN_REBUILD_RETRY_MS) {
            wait_ms = LONGWIN_REBUILD_RETRY_MS;
         }
         Sleep(wait_ms);
      }
      attempt++;
   }
}

/* -longwin：静止窗口运行给定的墙钟秒数；Present / Map 报设备移除或复位后重建再继续。 */
static void
run_longwin(D3D_FEATURE_LEVEL fl, ID3D11Device **pdev, ID3D11DeviceContext **pctx)
{
   HWND hwnd = NULL;
   longwin_target t;
   unsigned long long removals = 0, rebuilds = 0, rebuild_failures = 0, frames = 0;
   int last_frame_ok = 0, setup_ok = 1;
   const char *call = "";
   LARGE_INTEGER t0;
   double dur_ms = 0.0;
   uint32_t next_report = 1000u;

   memset(&t, 0, sizeof(t));

   step_begin("longwin: window");
   hwnd = win_open("d3d11probe -longwin", g_win_w, g_win_h);
   if (hwnd == NULL) {
      char msg[96];
      snprintf(msg, sizeof(msg), "CreateWindowEx failed, gle=%lu", (unsigned long)GetLastError());
      step_fail(msg);
      count(0, "longwin");
      return;
   }
   printf("(%ux%u at 64,64) ", g_win_w, g_win_h);
   step_ok();

   step_begin("longwin: swapchain (B8G8R8A8, 2 buffers, DISCARD, BitBlt model)");
   {
      const char *what = "";
      HRESULT hr = S_OK;
      if (longwin_build(&t, *pdev, hwnd, &what, &hr)) {
         step_ok();
      } else {
         step_fail("swapchain / back buffer / RTV setup failed");
         printf("    step=%s hr=0x%08lx\n", what, (unsigned long)hr);
         setup_ok = 0;
      }
   }
   if (setup_ok) {
      /* kit_ready 自己打 step 行；不再包一层，免得两行挤在一起 */
      if (kit_ready(&t.k, *pdev, *pctx) > 0) {
         t.kit = 1;
      } else {
         /* kit_ready 开头已 memset；失败时部分建成的对象也要放掉，避免泄漏 */
         kit_free(&t.k);
         printf("\nERROR: longwin: draw kit failed; the longwin picture cannot be drawn\n");
         setup_ok = 0;
      }
   }

   if (setup_ok) {
      printf("\n    longwin window %ux%u at (64,64), picture background=%.2f,%.2f,%.2f triangle=%.2f,%.2f,%.2f "
             "in the top-left quarter, static, %u s wall clock\n",
             g_win_w, g_win_h, LONGWIN_BG_R, LONGWIN_BG_G, LONGWIN_BG_B, LONGWIN_TRI_R, LONGWIN_TRI_G,
             LONGWIN_TRI_B, g_longwin_seconds);
      printf("    longwin Present(1,0) about every 16 ms; rebuilds on DEVICE_REMOVED / DEVICE_RESET\n");
      fflush(stdout);
      dur_ms = 1000.0 * (double)g_longwin_seconds;
      QueryPerformanceCounter(&t0);

      for (;;) {
         LARGE_INTEGER now;
         QueryPerformanceCounter(&now);
         const double el = (double)(now.QuadPart - t0.QuadPart) * 1000.0 / (double)g_qpf.QuadPart;

         /* 时间到且最后一帧成功才收；刚重建过（last_frame_ok = 0）时再画一帧，让最后一帧是重建后的成功帧 */
         if (frames > 0 && last_frame_ok && el >= dur_ms) {
            break;
         }
         /* 时间到之后再给 15 s 收尾：设备被反复移除、帧一直交不出去时不会运行不完（看门狗不会先杀掉），
          * 按"最后一帧失败"收，判据自己会写出失败 */
         if (el >= dur_ms + LONGWIN_TAIL_MS) {
            printf("\n    longwin: %llu s past the requested %u s and no frame has been presented since the last "
                   "rebuild; stopping (last frame failed)\n",
                   (unsigned long long)(el / 1000.0), g_longwin_seconds);
            fflush(stdout);
            break;
         }
         const HRESULT hr = longwin_frame(&t, *pctx, &call);
         if (FAILED(hr)) {
            const HRESULT reason = *pdev != NULL ? (*pdev)->lpVtbl->GetDeviceRemovedReason(*pdev) : S_OK;
            if (longwin_device_gone(hr) || longwin_device_gone(reason)) {
               removals++;
               printf("\n    longwin removal %llu: %s hr=0x%08lx GetDeviceRemovedReason=0x%08lx; releasing all "
                      "objects\n",
                      removals, call, (unsigned long)hr, (unsigned long)reason);
               fflush(stdout);
               last_frame_ok = 0;
                if (longwin_rebuild(fl, &t, hwnd, pdev, pctx, removals)) {
                  rebuilds++;
                  printf("    longwin rebuild %llu ok\n", rebuilds);
               } else {
                  rebuild_failures++;
                  printf("    longwin rebuild %llu failed\n", rebuilds + rebuild_failures);
               }
               fflush(stdout);
               if (rebuild_failures != 0) {
                  break;
               }
               continue; /* 重建成功后立刻再画一帧 */
            }
            printf("\n    longwin frame failed: %s hr=0x%08lx GetDeviceRemovedReason=0x%08lx (not a removal; "
                   "stopping)\n",
                   call, (unsigned long)hr, (unsigned long)reason);
            last_frame_ok = 0;
            break;
         }
         last_frame_ok = 1;
         frames++;
         win_pump();
         if (el >= (double)next_report) {
            printf("    longwin t=%llu s frames=%llu x %ux%u, removals=%llu rebuilds=%llu\n",
                   (unsigned long long)(el / 1000.0), frames, g_win_w, g_win_h, removals, rebuilds);
            fflush(stdout);
            while ((double)next_report <= el) {
               next_report += 1000u;
            }
         }
         Sleep(16);
      }
   }

   /* 撤窗规则同 -window：至少显示 1 秒，先隐藏再放交换链（否则客户区退回白底） */
   if (hwnd != NULL) {
      win_retire(hwnd);
   }
   longwin_free(&t);
   if (hwnd != NULL) {
      DestroyWindow(hwnd);
      win_pump();
   }

   printf("    longwin removals=%llu rebuilds=%llu rebuild_failures=%llu frames=%llu\n", removals, rebuilds,
          rebuild_failures, frames);
   printf("    longwin last_frame=%s\n", last_frame_ok ? "ok" : "failed");
   count(setup_ok && frames > 0 && last_frame_ok && rebuild_failures == 0 && removals == rebuilds, "longwin");
}

/* ---- -d3d111：D3D11.1 接口探针 ----------------------------------------------------------------------------- */

/* -d3d111 的 VS 读常量缓冲窗口（VSSetConstantBuffers1 绑的偏移段）里的颜色传给 PS 原样输出；
 * SV_VertexID 出全屏三角，不绑顶点缓冲。SM 4.0：FL 10_0 起都能运行（板上现驱动 = FL 10_1 基线）。 */
#define HLSL111_VO "struct VC { float4 p : SV_Position; float4 c : COLOR0; };\n"
#define HLSL111_VS_CB HLSL111_VO "cbuffer cb : register(b0) { float4 color; };\n"                                  \
   "VC vs_cbo(uint id : SV_VertexID) { VC o; float2 v = float2(id == 1 ? 3.0f : -1.0f, id == 2 ? 3.0f : -1.0f);\n" \
   "  o.p = float4(v, 0.0f, 1.0f); o.c = color; return o; }\n"
#define HLSL111_PS_PASS HLSL111_VO "float4 ps_pass(VC i) : SV_Target { return i.c; }\n"

/* CheckFeatureSupport 走 ID3D11Device1（拿得到时）：11.1 新增的几个枚举值 Win8+ 运行时两个入口
 * 都收，QI 不到 dev1 时退 ID3D11Device，让能力打印不缺行。 */
static HRESULT
d3d111_fs(ID3D11Device *dev, ID3D11Device1 *dev1, D3D11_FEATURE f, void *data, UINT size)
{
   if (dev1 != NULL) {
      return dev1->lpVtbl->CheckFeatureSupport(dev1, f, data, size);
   }
   return dev->lpVtbl->CheckFeatureSupport(dev, f, data, size);
}

/* 整张 RT（B8G8R8A8）与 want（B,G,R,A 内存序）逐像素比对；1 = 一致。首个坏像素按本文件既有写法打出 */
static int
d3d111_img_ok(unsigned char *img, unsigned w, unsigned h, const unsigned char want[4], const char *item)
{
   for (unsigned y = 0; y < h; y++) {
      for (unsigned x = 0; x < w; x++) {
         const unsigned char *p = img + (size_t)(y * w + x) * 4;
         if (px_bad(p, want)) {
            bad_px(item, x, y, p, want, img);
            return 0;
         }
      }
   }
   return 1;
}

static void
run_d3d111(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   step_begin("d3d111 (D3D11.1 interfaces)");

   /* ① 三个接口（判据 d3d111_ifaces）：11.1 一层的 API 表面由运行时实现，基线先记它给不给 */
   ID3D11Device1 *dev1 = NULL;
   ID3D11DeviceContext1 *ctx1 = NULL;
   IDXGIDevice2 *dx2 = NULL;
   const HRESULT hd = dev->lpVtbl->QueryInterface(dev, &IID_ID3D11Device1, (void **)&dev1);
   const HRESULT hc = ctx->lpVtbl->QueryInterface(ctx, &IID_ID3D11DeviceContext1, (void **)&ctx1);
   const HRESULT hx = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice2, (void **)&dx2);
   printf("\n    interfaces   ID3D11Device1 hr=0x%08lx, ID3D11DeviceContext1 hr=0x%08lx, IDXGIDevice2 hr=0x%08lx",
          (unsigned long)hd, (unsigned long)hc, (unsigned long)hx);
   count(SUCCEEDED(hd) && dev1 != NULL && SUCCEEDED(hc) && ctx1 != NULL && SUCCEEDED(hx) && dx2 != NULL,
         "d3d111_ifaces");

   /* ② CheckFeatureSupport 原样打印：仅记录，不判；调用失败打印 hr 与 n/a */
   {
      D3D11_FEATURE_DATA_THREADING v;
      memset(&v, 0, sizeof(v));
      const HRESULT hr = d3d111_fs(dev, dev1, D3D11_FEATURE_THREADING, &v, sizeof(v));
      printf("\n    fs threading  hr=0x%08lx", (unsigned long)hr);
      if (SUCCEEDED(hr)) {
         printf(" concurrent=%d commandlists=%d", v.DriverConcurrentCreates, v.DriverCommandLists);
      } else {
         printf(" n/a");
      }
   }
   {
      D3D11_FEATURE_DATA_DOUBLES v;
      memset(&v, 0, sizeof(v));
      const HRESULT hr = d3d111_fs(dev, dev1, D3D11_FEATURE_DOUBLES, &v, sizeof(v));
      printf("\n    fs doubles    hr=0x%08lx", (unsigned long)hr);
      if (SUCCEEDED(hr)) {
         printf(" double_ops=%d", v.DoublePrecisionFloatShaderOps);
      } else {
         printf(" n/a");
      }
   }
   {
      D3D11_FEATURE_DATA_D3D10_X_HARDWARE_OPTIONS v;
      memset(&v, 0, sizeof(v));
      const HRESULT hr = d3d111_fs(dev, dev1, D3D11_FEATURE_D3D10_X_HARDWARE_OPTIONS, &v, sizeof(v));
      printf("\n    fs d3d10x_hw  hr=0x%08lx", (unsigned long)hr);
      if (SUCCEEDED(hr)) {
         printf(" cs4x_raw_struct=%d", v.ComputeShaders_Plus_RawAndStructuredBuffers_Via_Shader_4_x);
      } else {
         printf(" n/a");
      }
   }
   {
      D3D11_FEATURE_DATA_D3D11_OPTIONS v;
      memset(&v, 0, sizeof(v));
      const HRESULT hr = d3d111_fs(dev, dev1, D3D11_FEATURE_D3D11_OPTIONS, &v, sizeof(v));
      printf("\n    fs d3d11_opts hr=0x%08lx", (unsigned long)hr);
      if (SUCCEEDED(hr)) {
         printf(" om_logic_op=%d uav_fsc=%d discard=%d upd_copy_flags=%d clearview=%d copy_overlap=%d"
                " cb_partial=%d cb_offset=%d map_noov_cb=%d map_noov_srv=%d ms_rtv_fsc1=%d sad4=%d"
                " ext_doubles=%d ext_sharing=%d",
                v.OutputMergerLogicOp, v.UAVOnlyRenderingForcedSampleCount, v.DiscardAPIsSeenByDriver,
                v.FlagsForUpdateAndCopySeenByDriver, v.ClearView, v.CopyWithOverlap,
                v.ConstantBufferPartialUpdate, v.ConstantBufferOffsetting,
                v.MapNoOverwriteOnDynamicConstantBuffer, v.MapNoOverwriteOnDynamicBufferSRV,
                v.MultisampleRTVWithForcedSampleCountOne, v.SAD4ShaderInstructions,
                v.ExtendedDoublesShaderInstructions, v.ExtendedResourceSharing);
      } else {
         printf(" n/a");
      }
   }
   {
      D3D11_FEATURE_DATA_ARCHITECTURE_INFO v;
      memset(&v, 0, sizeof(v));
      const HRESULT hr = d3d111_fs(dev, dev1, D3D11_FEATURE_ARCHITECTURE_INFO, &v, sizeof(v));
      printf("\n    fs arch_info  hr=0x%08lx", (unsigned long)hr);
      if (SUCCEEDED(hr)) {
         printf(" tile_based_deferred=%d", v.TileBasedDeferredRenderer);
      } else {
         printf(" n/a");
      }
   }
   {
      D3D11_FEATURE_DATA_SHADER_MIN_PRECISION_SUPPORT v;
      memset(&v, 0, sizeof(v));
      const HRESULT hr = d3d111_fs(dev, dev1, D3D11_FEATURE_SHADER_MIN_PRECISION_SUPPORT, &v, sizeof(v));
      printf("\n    fs min_prec   hr=0x%08lx", (unsigned long)hr);
      if (SUCCEEDED(hr)) {
         printf(" pixel=0x%08x all_other=0x%08x", v.PixelShaderMinPrecision, v.AllOtherShaderStagesMinPrecision);
      } else {
         printf(" n/a");
      }
   }

   if (ctx1 == NULL) {
      /* 运行时不给 Context1：ClearView / DiscardResource / VSSetConstantBuffers1 三个入口都取不到 */
      printf("\n    no ID3D11DeviceContext1: ClearView / DiscardResource / VSSetConstantBuffers1 cannot run\n");
      count(0, "d3d111_clearview");
      count(0, "d3d111_discard");
      count(0, "d3d111_vs_cb1");
      step_fail("no ID3D11DeviceContext1 from the runtime");
      FL_REL(dx2);
      FL_REL(dev1);
      return;
   }

   /* 三段判据共用的 64x64 RT + RTV */
   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = RT_SIZE;
   td.Height = RT_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   ID3D11Texture2D *rt = NULL;
   int infra = SUCCEEDED(dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &rt)) && rt != NULL;
   ID3D11RenderTargetView *rtv = NULL;
   if (infra) {
      D3D11_RENDER_TARGET_VIEW_DESC rv;
      memset(&rv, 0, sizeof(rv));
      rv.Format = td.Format;
      rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
      infra = SUCCEEDED(dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)rt, &rv, &rtv)) && rtv != NULL;
   }

   /* ③ ClearView（判据 d3d111_clearview）：整张 RT 清成第一种色，读回逐像素比对 */
   const float cv1[4] = { 0x3C / 255.0f, 0x0F / 255.0f, 0xF0 / 255.0f, 1.0f };
   const unsigned char want1[4] = { 0xF0, 0x0F, 0x3C, 0xFF }; /* B,G,R,A 内存序 */
   int cv_ok = 0;
   if (infra) {
      ctx1->lpVtbl->ClearView(ctx1, (ID3D11View *)rtv, cv1, NULL, 0);
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(dev, ctx, rt, &w, &h);
      if (img == NULL) {
         printf("\n    clearview     staging readback failed");
      } else {
         cv_ok = d3d111_img_ok(img, w, h, want1, "d3d111_clearview");
         printf("\n    clearview     64x64 -> RGBA(60,15,240,255); readback=%s", cv_ok ? "match" : "mismatch");
         free(img);
      }
   } else {
      printf("\n    clearview     render target setup failed");
   }
   count(cv_ok, "d3d111_clearview");

   /* ④ DiscardResource（判据 d3d111_discard）：丢弃后内容规格上"未定义"，先读回记 kept/lost（只记录），
    * 再清成第二种色读回：设备没被搞挂（GetDeviceRemovedReason 仍 S_OK）且第二次读回一致才 PASS */
   const float cv2[4] = { 0x10 / 255.0f, 0xE0 / 255.0f, 0x50 / 255.0f, 1.0f };
   const unsigned char want2[4] = { 0x50, 0xE0, 0x10, 0xFF };
   int dis_ok = 0;
   if (infra) {
      ctx1->lpVtbl->DiscardResource(ctx1, (ID3D11Resource *)rt);
      const char *kept = "readback-failed";
      unsigned w = 0, h = 0;
      unsigned char *img = snap_rgba(dev, ctx, rt, &w, &h);
      if (img != NULL) {
         kept = d3d111_img_ok(img, w, h, want1, "d3d111_discard(post)") ? "preserved" : "changed";
         free(img);
      }
      ctx1->lpVtbl->ClearView(ctx1, (ID3D11View *)rtv, cv2, NULL, 0);
      img = snap_rgba(dev, ctx, rt, &w, &h);
      if (img == NULL) {
         printf("\n    discard       after-content %s; second clear readback failed", kept);
      } else {
         const HRESULT rsn = dev->lpVtbl->GetDeviceRemovedReason(dev);
         dis_ok = rsn == S_OK && d3d111_img_ok(img, w, h, want2, "d3d111_discard");
         printf("\n    discard       after-content %s; reclear -> RGBA(16,224,80,255) readback=%s removed=0x%08lx",
                kept, dis_ok ? "match" : "mismatch", (unsigned long)rsn);
         free(img);
      }
   } else {
      printf("\n    discard       render target setup failed");
   }
   count(dis_ok, "d3d111_discard");

   /* ⑤ VSSetConstantBuffers1（判据 d3d111_vs_cb1）：64 槽 float4 的 DEFAULT 常量缓冲按 first=16 / num=16
    * 绑进 VS 的 b0，VS 读窗口第 0 个 float4（= 槽 16 的颜色，槽 0 是另一种色）画全屏三角读回比对；另
    * VSGetConstantBuffers1 读回绑定核对缓冲与偏移。first / num 都取 16 的倍数（=256 B 粒度）：MSDN 规定
    * 二者必须是 16 个常量的倍数，否则运行时把整个调用悄悄丢掉（本机 NVIDIA / WARP 实测：first=4 时绑定
    * 被丢、槽位保持空）。缺 d3dcompiler_47.dll / 编不出时 SKIP（既有口径）。 */
   int cb_ok = 0, cb_skip = 0;
   if (infra) {
      float pat[64][4];
      unsigned char cb_want[4] = { 0, 0, 0, 0 };
      for (int i = 0; i < 64; i++) {
         const unsigned r = (17u * (unsigned)i) & 0xFFu;
         const unsigned g = (255u - 17u * (unsigned)i) & 0xFFu;
         const unsigned b = (73u * (unsigned)i + 7u) & 0xFFu;
         pat[i][0] = r / 255.0f;
         pat[i][1] = g / 255.0f;
         pat[i][2] = b / 255.0f;
         pat[i][3] = 1.0f;
         if (i == 16) {
            cb_want[0] = (unsigned char)b;
            cb_want[1] = (unsigned char)g;
            cb_want[2] = (unsigned char)r;
            cb_want[3] = 0xFF;
         }
      }
      D3D11_BUFFER_DESC bd;
      memset(&bd, 0, sizeof(bd));
      bd.Usage = D3D11_USAGE_DEFAULT;
      bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
      bd.ByteWidth = sizeof(pat); /* 1024 B，16 对齐的整数倍 */
      D3D11_SUBRESOURCE_DATA init;
      memset(&init, 0, sizeof(init));
      init.pSysMem = pat;
      ID3D11Buffer *cb = NULL;
      int have_cb = SUCCEEDED(dev->lpVtbl->CreateBuffer(dev, &bd, &init, &cb)) && cb != NULL;
      if (!have_cb) {
         printf("\n    vs_cb1        CreateBuffer (constant buffer) failed");
      }
      ID3D11VertexShader *vs = NULL;
      ID3D11PixelShader *ps = NULL;
      ID3D11RasterizerState *rs = NULL;
      if (have_cb) {
         ID3DBlob *vb = compile_hlsl(HLSL111_VS_CB, "vs_cbo", "vs_4_0");
         ID3DBlob *pb = compile_hlsl(HLSL111_PS_PASS, "ps_pass", "ps_4_0");
         if (vb == NULL || pb == NULL) {
            cb_skip = 1; /* 原因 compile_hlsl 已打 */
         } else {
            int sh_ok =
               SUCCEEDED(dev->lpVtbl->CreateVertexShader(dev, vb->lpVtbl->GetBufferPointer(vb),
                                                         vb->lpVtbl->GetBufferSize(vb), NULL, &vs)) &&
               vs != NULL &&
               SUCCEEDED(dev->lpVtbl->CreatePixelShader(dev, pb->lpVtbl->GetBufferPointer(pb),
                                                        pb->lpVtbl->GetBufferSize(pb), NULL, &ps)) &&
               ps != NULL;
            if (!sh_ok) {
               printf("\n    vs_cb1        CreateVertexShader / CreatePixelShader failed");
            } else {
               D3D11_RASTERIZER_DESC rd;
               memset(&rd, 0, sizeof(rd));
               rd.FillMode = D3D11_FILL_SOLID;
               rd.CullMode = D3D11_CULL_NONE; /* 全屏三角的绕序不进判据（kit_ready 同款） */
               int rs_ok = SUCCEEDED(dev->lpVtbl->CreateRasterizerState(dev, &rd, &rs)) && rs != NULL;
               if (!rs_ok) {
                  printf("\n    vs_cb1        CreateRasterizerState failed");
               } else {
                  const UINT first = 16, num = 16; /* VS 的 b0 窗口 = 槽 16..31（字节 256..511） */
                  ctx1->lpVtbl->VSSetConstantBuffers1(ctx1, 0, 1, &cb, &first, &num);
                  ID3D11Buffer *gb = NULL;
                  UINT gf = 0, gn = 0;
                  ctx1->lpVtbl->VSGetConstantBuffers1(ctx1, 0, 1, &gb, &gf, &gn);
                  const int get_ok = gb == cb && gf == first && gn == num;
                  const float black[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                  D3D11_VIEWPORT vp = { 0.0f, 0.0f, (float)RT_SIZE, (float)RT_SIZE, 0.0f, 1.0f };
                  ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, black);
                  ctx->lpVtbl->OMSetRenderTargets(ctx, 1, &rtv, NULL);
                  ctx->lpVtbl->RSSetViewports(ctx, 1, &vp);
                  ctx->lpVtbl->RSSetState(ctx, rs);
                  ctx->lpVtbl->IASetPrimitiveTopology(ctx, D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                  ctx->lpVtbl->IASetInputLayout(ctx, NULL);
                  ctx->lpVtbl->IASetVertexBuffers(ctx, 0, 0, NULL, NULL, NULL);
                  ctx->lpVtbl->VSSetShader(ctx, vs, NULL, 0);
                  ctx->lpVtbl->PSSetShader(ctx, ps, NULL, 0);
                  ctx->lpVtbl->Draw(ctx, 3, 0);
                  unsigned w = 0, h = 0;
                  unsigned char *img = snap_rgba(dev, ctx, rt, &w, &h);
                  if (img == NULL) {
                     printf("\n    vs_cb1        staging readback failed");
                  } else {
                     const int draw_ok = d3d111_img_ok(img, w, h, cb_want, "d3d111_vs_cb1");
                     cb_ok = draw_ok && get_ok;
                     printf("\n    vs_cb1        bind first=%u num=%u -> VS sees slot 16 RGBA(16,239,151,255);"
                            " readback=%s get1=%s (buf=%s first=%u num=%u)",
                            first, num, draw_ok ? "match" : "mismatch", get_ok ? "ok" : "wrong",
                            gb == cb ? "same" : "different", gf, gn);
                     free(img);
                  }
                  FL_REL(gb);
               }
            }
         }
         FL_REL(vb);
         FL_REL(pb);
      }
      FL_REL(rs);
      FL_REL(ps);
      FL_REL(cb);
   } else {
      printf("\n    vs_cb1        render target setup failed");
   }
   if (cb_skip) {
      count_skip("d3d111_vs_cb1");
   } else {
      count(cb_ok, "d3d111_vs_cb1");
   }

   if (infra) {
      step_ok();
   } else {
      step_fail("d3d111 render target setup failed");
   }
   FL_REL(rtv);
   FL_REL(rt);
   FL_REL(dx2);
   FL_REL(ctx1);
   FL_REL(dev1);
}

/* ---- -rotate：视图复用跨过交换链缓冲身份轮换 ------------------------------- */
#define ROT_FRAMES 6u

/* B8G8R8A8 的内存序；清屏时换成 RGBA 浮点，读回仍逐字节比。 */
static const uint8_t rot_colors[ROT_FRAMES][4] = {
   { 0xff, 0x00, 0x00, 0xff }, { 0x00, 0xff, 0x00, 0xff }, { 0x00, 0x00, 0xff, 0xff },
   { 0xff, 0xff, 0x00, 0xff }, { 0xff, 0x00, 0xff, 0xff }, { 0x00, 0xff, 0xff, 0xff },
};

/* 每项各建一条无窗口、无 DirectComposition visual 的独立合成交换链。what 用来区分建链失败（SKIP）
 * 与取得 factory 等基础设施失败（FAIL）。 */
static HRESULT
rot_swapchain(ID3D11Device *dev, UINT usage, IDXGISwapChain1 **sc, const char **what)
{
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   IDXGIFactory2 *fac2 = NULL;
   DXGI_SWAP_CHAIN_DESC1 d;
   HRESULT hr;

   *sc = NULL;
   *what = "QueryInterface(IDXGIDevice)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      *what = "IDXGIDevice::GetAdapter";
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      *what = "IDXGIAdapter::GetParent(IDXGIFactory)";
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (SUCCEEDED(hr) && fac != NULL) {
      *what = "QueryInterface(IDXGIFactory2)";
      hr = fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory2, (void **)&fac2);
   }
   if (SUCCEEDED(hr) && fac2 == NULL) {
      hr = E_NOINTERFACE;
   }
   if (SUCCEEDED(hr)) {
      memset(&d, 0, sizeof(d));
      d.Width = RT_SIZE;
      d.Height = RT_SIZE;
      d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      d.SampleDesc.Count = 1;
      d.BufferUsage = usage;
      d.BufferCount = 2;
      d.Scaling = DXGI_SCALING_STRETCH;
      d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
      d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      *what = "CreateSwapChainForComposition";
      hr = fac2->lpVtbl->CreateSwapChainForComposition(fac2, (IUnknown *)dev, &d, NULL, sc);
      if (SUCCEEDED(hr) && *sc == NULL) {
         hr = E_FAIL;
      }
   }
   FL_REL(fac2);
   FL_REL(fac);
   FL_REL(ad);
   FL_REL(dxdev);
   return hr;
}

/* 非交互会话建不了合成交换链属于环境限制；其它会话的同类失败仍按判据 FAIL。 */
static int
rot_session0(void)
{
   DWORD session = 1;
   return ProcessIdToSessionId(GetCurrentProcessId(), &session) && session == 0;
}

static HRESULT
rot_texture(ID3D11Device *dev, DXGI_FORMAT format, D3D11_USAGE usage, UINT bind, UINT cpu, ID3D11Texture2D **tex)
{
   D3D11_TEXTURE2D_DESC d;
   memset(&d, 0, sizeof(d));
   d.Width = RT_SIZE;
   d.Height = RT_SIZE;
   d.MipLevels = 1;
   d.ArraySize = 1;
   d.Format = format;
   d.SampleDesc.Count = 1;
   d.Usage = usage;
   d.BindFlags = bind;
   d.CPUAccessFlags = cpu;
   return dev->lpVtbl->CreateTexture2D(dev, &d, NULL, tex);
}

/* 只保留中心 (31,31),(32,31),(31,32),(32,32) 的 16 字节；每次 Present 前调用。 */
static HRESULT
rot_read_center(ID3D11DeviceContext *ctx, ID3D11Texture2D *src, ID3D11Texture2D *stg, uint8_t out[16])
{
   D3D11_MAPPED_SUBRESOURCE m;
   HRESULT hr;
   memset(out, 0, 16);
   memset(&m, 0, sizeof(m));
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)stg, (ID3D11Resource *)src);
   hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)stg, 0, D3D11_MAP_READ, 0, &m);
   if (FAILED(hr)) {
      return hr;
   }
   if (m.pData == NULL) {
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
      return E_FAIL;
   }
   if (m.RowPitch < 36u * 4u) {
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
      return E_FAIL;
   }
   for (unsigned y = 31; y <= 32; ++y) {
      for (unsigned x = 31; x <= 32; ++x) {
         const unsigned i = ((y - 31u) * 2u + (x - 31u)) * 4u;
         memcpy(out + i, (const uint8_t *)m.pData + (size_t)y * m.RowPitch + x * 4u, 4);
      }
   }
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)stg, 0);
   return S_OK;
}

static void
rot_show_px(const char *label, const uint8_t p[16])
{
   printf(" %s=[", label);
   for (unsigned i = 0; i < 4; ++i) {
      printf("%s%02x%02x%02x%02x", i != 0 ? " " : "", p[i * 4], p[i * 4 + 1], p[i * 4 + 2], p[i * 4 + 3]);
   }
   printf("]");
}

/* 所有 FAIL 都带帧号、两边各四个像素和缓冲 0 的 D3D 对象地址；建立阶段的帧号记 0。 */
static void
rot_fail(const char *item, unsigned frame, const char *what, HRESULT hr, ID3D11Texture2D *bb,
         const uint8_t got[16], const uint8_t want[16], int vp)
{
   printf("\n    %s frame=%u step=%s hr=0x%08lx bb=%p\n     ", item, frame, what, (unsigned long)hr, (void *)bb);
   rot_show_px(vp ? "bb_px" : "got_px", got);
   rot_show_px(vp ? "ref_px" : "want_px", want);
   printf("\n");
}

/* RTV 与 UAV 只差建链 usage、视图种类和 Clear 调用；判据与读回路径完全相同。 */
static void
run_rot_clear(ID3D11Device *dev, ID3D11DeviceContext *ctx, int uav)
{
   const char *item = uav ? "rot_uav" : "rot_rtv";
   const char *what = "setup";
   IDXGISwapChain1 *sc = NULL;
   ID3D11Texture2D *bb = NULL, *stg = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11UnorderedAccessView *view = NULL;
   uint8_t got[16] = { 0 }, want[16] = { 0 };
   HRESULT hr;
   int ok = 0, skip = 0;
   unsigned failed_frame = 0;

   step_begin(item);
   hr = rot_swapchain(dev,
                      uav ? (DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_UNORDERED_ACCESS)
                          : DXGI_USAGE_RENDER_TARGET_OUTPUT,
                      &sc, &what);
   if (FAILED(hr)) {
      skip = strcmp(what, "CreateSwapChainForComposition") == 0 && (uav || rot_session0());
      goto out;
   }
   what = "GetBuffer(0)";
   hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
   if (FAILED(hr) || bb == NULL) {
      goto out;
   }
   if (uav) {
      what = "CreateUnorderedAccessView";
      hr = dev->lpVtbl->CreateUnorderedAccessView(dev, (ID3D11Resource *)bb, NULL, &view);
      if (FAILED(hr) || view == NULL) {
         goto out;
      }
   } else {
      what = "CreateRenderTargetView";
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, NULL, &rtv);
      if (FAILED(hr) || rtv == NULL) {
         goto out;
      }
   }
   what = "CreateTexture2D(staging)";
   hr = rot_texture(dev, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, &stg);
   if (FAILED(hr) || stg == NULL) {
      goto out;
   }

   ok = 1;
   for (unsigned k = 1; k <= ROT_FRAMES; ++k) {
      const uint8_t *c = rot_colors[k - 1];
      const float rgba[4] = { c[2] / 255.0f, c[1] / 255.0f, c[0] / 255.0f, c[3] / 255.0f };
      for (unsigned i = 0; i < 4; ++i) {
         memcpy(want + i * 4, c, 4);
      }
      if (uav) {
         ctx->lpVtbl->ClearUnorderedAccessViewFloat(ctx, view, rgba);
      } else {
         ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, rgba);
      }
      hr = rot_read_center(ctx, bb, stg, got);
      if (FAILED(hr)) {
         ok = 0;
         what = "CopyResource/Map center pixels";
         failed_frame = k;
         rot_fail(item, k, what, hr, bb, got, want, 0);
         break;
      }
      if (memcmp(got, want, 16) != 0) {
         ok = 0;
         what = "center pixels differ from this frame's clear color";
         failed_frame = k;
         rot_fail(item, k, what, S_OK, bb, got, want, 0);
      }
      hr = sc->lpVtbl->Present(sc, 0, 0);
      if (FAILED(hr)) {
         ok = 0;
         what = "Present(0,0)";
         failed_frame = k;
         rot_fail(item, k, what, hr, bb, got, want, 0);
         break;
      }
   }

out:
   if (skip) {
      printf(" SKIP hr=0x%08lx (%s)\n", (unsigned long)hr, what);
      printf("TEST %-14s SKIP hr=0x%08lx reason=%s\n", item, (unsigned long)hr, what);
   } else {
      if (!ok) {
         step_fail(failed_frame != 0 ? "one or more frames failed; see per-frame details" : what);
         if (failed_frame == 0) {
            rot_fail(item, 0, what, hr, bb, got, want, 0);
         }
      } else {
         step_ok();
      }
      count(ok, item);
   }
   ctx->lpVtbl->Flush(ctx);
   FL_REL(view);
   FL_REL(rtv);
   FL_REL(stg);
   FL_REL(bb);
   FL_REL(sc);
}

/* 每次 Blt 都重设完整状态，避免前一次输出或前一帧的默认状态参与判据。 */
static HRESULT
rot_vp_blt(ID3D11VideoContext *vc, ID3D11VideoProcessor *pp, ID3D11VideoProcessorInputView *iv,
           ID3D11VideoProcessorOutputView *ov)
{
   D3D11_VIDEO_PROCESSOR_COLOR_SPACE cs;
   D3D11_VIDEO_PROCESSOR_STREAM st;
   RECT rc;

   rc.left = 0;
   rc.top = 0;
   rc.right = RT_SIZE;
   rc.bottom = RT_SIZE;
   memset(&cs, 0, sizeof(cs)); /* 输入：BT.601、有限范围 YCbCr。 */
   cs.Nominal_Range = 1;
   vc->lpVtbl->VideoProcessorSetStreamColorSpace(vc, pp, 0, &cs);
   memset(&cs, 0, sizeof(cs)); /* 输出：全范围 RGB。 */
   vc->lpVtbl->VideoProcessorSetOutputColorSpace(vc, pp, &cs);
   vc->lpVtbl->VideoProcessorSetStreamSourceRect(vc, pp, 0, TRUE, &rc);
   vc->lpVtbl->VideoProcessorSetStreamDestRect(vc, pp, 0, TRUE, &rc);
   vc->lpVtbl->VideoProcessorSetOutputTargetRect(vc, pp, TRUE, &rc);
   memset(&st, 0, sizeof(st));
   st.Enable = TRUE;
   st.pInputSurface = iv;
   return vc->lpVtbl->VideoProcessorBlt(vc, pp, ov, 0, 1, &st);
}

static void
run_rot_vp(ID3D11Device *dev, ID3D11DeviceContext *ctx)
{
   const char *item = "rot_vp_out";
   const char *what = "setup";
   IDXGISwapChain1 *sc = NULL;
   ID3D11VideoDevice *vdev = NULL;
   ID3D11VideoContext *vctx = NULL;
   ID3D11VideoProcessorEnumerator *en = NULL;
   ID3D11VideoProcessor *pp = NULL;
   ID3D11Texture2D *bb = NULL, *input = NULL, *ref = NULL, *bb_stg = NULL, *ref_stg = NULL;
   ID3D11VideoProcessorInputView *iv = NULL;
   ID3D11VideoProcessorOutputView *bb_ov = NULL, *ref_ov = NULL;
   D3D11_VIDEO_PROCESSOR_CONTENT_DESC cd;
   D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC ivd;
   D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC ovd;
   uint8_t nv12[RT_SIZE * RT_SIZE + RT_SIZE * (RT_SIZE / 2u)];
   uint8_t bb_px[16] = { 0 }, ref_px[16] = { 0 };
   HRESULT hr;
   int ok = 0, skip = 0;
   unsigned failed_frame = 0;

   step_begin(item);
   hr = rot_swapchain(dev, DXGI_USAGE_RENDER_TARGET_OUTPUT, &sc, &what);
   if (FAILED(hr)) {
      skip = strcmp(what, "CreateSwapChainForComposition") == 0 && rot_session0();
      goto out;
   }
   what = "GetBuffer(0)";
   hr = sc->lpVtbl->GetBuffer(sc, 0, &IID_ID3D11Texture2D, (void **)&bb);
   if (FAILED(hr) || bb == NULL) {
      goto out;
   }
   what = "QueryInterface(ID3D11VideoDevice)";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D11VideoDevice, (void **)&vdev);
   if (FAILED(hr) || vdev == NULL) {
      goto out;
   }
   what = "QueryInterface(ID3D11VideoContext)";
   hr = ctx->lpVtbl->QueryInterface(ctx, &IID_ID3D11VideoContext, (void **)&vctx);
   if (FAILED(hr) || vctx == NULL) {
      goto out;
   }
   what = "CreateTexture2D(NV12 input)";
   hr = rot_texture(dev, DXGI_FORMAT_NV12, D3D11_USAGE_DEFAULT, 0, 0, &input);
   if (FAILED(hr) || input == NULL) {
      goto out;
   }
   what = "CreateTexture2D(BGRA reference render target)";
   hr = rot_texture(dev, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, &ref);
   if (FAILED(hr) || ref == NULL) {
      goto out;
   }
   what = "CreateTexture2D(swapchain staging)";
   hr = rot_texture(dev, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, &bb_stg);
   if (FAILED(hr) || bb_stg == NULL) {
      goto out;
   }
   what = "CreateTexture2D(reference staging)";
   hr = rot_texture(dev, DXGI_FORMAT_B8G8R8A8_UNORM, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, &ref_stg);
   if (FAILED(hr) || ref_stg == NULL) {
      goto out;
   }

   memset(&cd, 0, sizeof(cd));
   cd.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
   cd.InputWidth = RT_SIZE;
   cd.InputHeight = RT_SIZE;
   cd.OutputWidth = RT_SIZE;
   cd.OutputHeight = RT_SIZE;
   cd.InputFrameRate.Numerator = 30;
   cd.InputFrameRate.Denominator = 1;
   cd.OutputFrameRate.Numerator = 30;
   cd.OutputFrameRate.Denominator = 1;
   cd.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
   what = "CreateVideoProcessorEnumerator";
   hr = vdev->lpVtbl->CreateVideoProcessorEnumerator(vdev, &cd, &en);
   if (FAILED(hr) || en == NULL) {
      goto out;
   }
   what = "CreateVideoProcessor";
   hr = vdev->lpVtbl->CreateVideoProcessor(vdev, en, 0, &pp);
   if (FAILED(hr) || pp == NULL) {
      goto out;
   }
   memset(&ivd, 0, sizeof(ivd));
   ivd.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
   what = "CreateVideoProcessorInputView";
   hr = vdev->lpVtbl->CreateVideoProcessorInputView(vdev, (ID3D11Resource *)input, en, &ivd, &iv);
   if (FAILED(hr) || iv == NULL) {
      goto out;
   }
   memset(&ovd, 0, sizeof(ovd));
   ovd.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
   what = "CreateVideoProcessorOutputView(swapchain)";
   hr = vdev->lpVtbl->CreateVideoProcessorOutputView(vdev, (ID3D11Resource *)bb, en, &ovd, &bb_ov);
   if (FAILED(hr) || bb_ov == NULL) {
      goto out;
   }
   what = "CreateVideoProcessorOutputView(reference)";
   hr = vdev->lpVtbl->CreateVideoProcessorOutputView(vdev, (ID3D11Resource *)ref, en, &ovd, &ref_ov);
   if (FAILED(hr) || ref_ov == NULL) {
      goto out;
   }

   ok = 1;
   for (unsigned k = 1; k <= ROT_FRAMES; ++k) {
      memset(nv12, 16 + 32 * k, RT_SIZE * RT_SIZE);
      memset(nv12 + RT_SIZE * RT_SIZE, 128, RT_SIZE * (RT_SIZE / 2u));
      ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)input, 0, NULL, nv12, RT_SIZE, 0);
      memset(bb_px, 0, sizeof(bb_px));
      memset(ref_px, 0, sizeof(ref_px));
      what = "VideoProcessorBlt(swapchain)";
      hr = rot_vp_blt(vctx, pp, iv, bb_ov);
      if (FAILED(hr)) {
         ok = 0;
         failed_frame = k;
         rot_fail(item, k, what, hr, bb, bb_px, ref_px, 1);
         break;
      }
      what = "VideoProcessorBlt(reference)";
      hr = rot_vp_blt(vctx, pp, iv, ref_ov);
      if (FAILED(hr)) {
         ok = 0;
         failed_frame = k;
         rot_fail(item, k, what, hr, bb, bb_px, ref_px, 1);
         break;
      }
      what = "CopyResource/Map swapchain center pixels";
      hr = rot_read_center(ctx, bb, bb_stg, bb_px);
      if (FAILED(hr)) {
         ok = 0;
         failed_frame = k;
         rot_fail(item, k, what, hr, bb, bb_px, ref_px, 1);
         break;
      }
      what = "CopyResource/Map reference center pixels";
      hr = rot_read_center(ctx, ref, ref_stg, ref_px);
      if (FAILED(hr)) {
         ok = 0;
         failed_frame = k;
         rot_fail(item, k, what, hr, bb, bb_px, ref_px, 1);
         break;
      }
      if (memcmp(bb_px, ref_px, 16) != 0) {
         ok = 0;
         what = "swapchain and reference center pixels differ";
         failed_frame = k;
         rot_fail(item, k, what, S_OK, bb, bb_px, ref_px, 1);
      }
      hr = sc->lpVtbl->Present(sc, 0, 0);
      if (FAILED(hr)) {
         ok = 0;
         what = "Present(0,0)";
         failed_frame = k;
         rot_fail(item, k, what, hr, bb, bb_px, ref_px, 1);
         break;
      }
   }

out:
   if (skip) {
      printf(" SKIP hr=0x%08lx (%s)\n", (unsigned long)hr, what);
      printf("TEST %-14s SKIP hr=0x%08lx reason=%s\n", item, (unsigned long)hr, what);
   } else {
      if (!ok) {
         step_fail(failed_frame != 0 ? "one or more frames failed; see per-frame details" : what);
         if (failed_frame == 0) {
            rot_fail(item, 0, what, hr, bb, bb_px, ref_px, 1);
         }
      } else {
         step_ok();
      }
      count(ok, item);
   }
   ctx->lpVtbl->Flush(ctx);
   FL_REL(bb_ov);
   FL_REL(ref_ov);
   FL_REL(iv);
   FL_REL(pp);
   FL_REL(en);
   FL_REL(vctx);
   FL_REL(vdev);
   FL_REL(bb_stg);
   FL_REL(ref_stg);
   FL_REL(input);
   FL_REL(ref);
   FL_REL(bb);
   FL_REL(sc);
}

static void
run_rotate(IDXGIAdapter1 *ad)
{
   static const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                            D3D_FEATURE_LEVEL_10_0 };
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   D3D_FEATURE_LEVEL got = (D3D_FEATURE_LEVEL)0;
   HRESULT hr;

   step_begin("rotate: BGRA + video device");
   hr = probe_create_device(ad, D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT, fls, 4, &dev,
                            &got, &ctx);
   printf("D3D11CreateDevice(BGRA_SUPPORT|VIDEO_SUPPORT) hr=0x%08lx fl=%s", (unsigned long)hr,
          SUCCEEDED(hr) ? fl_name(got) : "none");
   if (FAILED(hr) || dev == NULL || ctx == NULL) {
      static const char *const items[] = { "rot_rtv", "rot_uav", "rot_vp_out" };
      uint8_t zero[16] = { 0 };
      step_fail("BGRA + video device creation failed");
      for (unsigned i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
         rot_fail(items[i], 0, "create BGRA + video device", hr, NULL, zero, zero, 0);
         count(0, items[i]);
      }
   } else {
      step_ok();
      run_rot_clear(dev, ctx, 0);
      run_rot_clear(dev, ctx, 1);
      run_rot_vp(dev, ctx);
   }
   FL_REL(ctx);
   FL_REL(dev);
}

/* ---- -stereo：系统立体开放情况探针 ----------------------------------------------------
 * 口径与 -wsicaps 相同：被测调用的 HRESULT 是数据（系统不允许、不支持立体也是答案），PASS / FAIL
 * 只反映探针自己的基础设施（工厂、窗口、视图、子进程）有没有执行完。每项一行
 * `D11P-STEREO <名> …`；能力缺失与全屏立体交换链建不出来的项打 `SKIP reason=<…>`，不计 pass / fail。 */

#define STEREO_MAX_OUTPUTS 8u  /* 逐个输出口枚举的上限 */
#define STEREO_FIRST_MODES 8u  /* modes 行写出的前几条 */
#define STEREO_FS_FRAMES 120u  /* fullscreen 的呈现帧数：24 Hz 立体模式约 5 秒 */

/* -stereochild（内部参数，由 -stereo 的 array_share 父进程起）：同一 LUID 适配器上自建设备
 * （FL 11_1→10_0）→ QI ID3D11Device1 → OpenSharedResource1 打开父进程的两层数组纹理。
 * 单行纪律：只打一条关键行 `STEREOCHILD open=<0x…|n/a> step=<步> hr=0x… fl=<fl>`——open 是
 * OpenSharedResource1 的返回值；走不到它时 open=n/a、step / hr 是停下的那一步。退出码恒 0：
 * 打开失败也是要记录的回答，不是子进程自己的错误（崩溃 / 起不来由父进程按退出码与缺失的关键行识别）。 */
static int
run_stereo_child(unsigned long long handle, const LUID *luid)
{
   const char *step = "create_factory";
   const char *flname = "none";
   HRESULT hr = 0;
   int open_done = 0;
   HRESULT open_hr = 0;
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   ID3D11Device1 *d1 = NULL;
   ID3D11Texture2D *tex = NULL;
   IDXGIFactory1 *factory = NULL;
   IDXGIAdapter1 *ad = NULL;

   setvbuf(stdout, NULL, _IONBF, 0);
   g_step = "stereo_child";
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr) || factory == NULL) {
      goto done;
   }
   for (int i = 0;; i++) {
      IDXGIAdapter1 *a = NULL;
      if (factory->lpVtbl->EnumAdapters1(factory, i, &a) != S_OK || a == NULL) {
         break;
      }
      DXGI_ADAPTER_DESC1 d;
      memset(&d, 0, sizeof(d));
      a->lpVtbl->GetDesc1(a, &d);
      if (d.AdapterLuid.HighPart == luid->HighPart && d.AdapterLuid.LowPart == luid->LowPart) {
         ad = a;
         break;
      }
      a->lpVtbl->Release(a);
   }
   if (ad == NULL) {
      hr = 0; /* 适配器没找到：没有可报的 HRESULT，照实记 0x0（run_share_child 同款口径） */
      goto done;
   }
   {
      static const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                               D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
      D3D_FEATURE_LEVEL got = 0;
      step = "create_device";
      for (int i = 0; i < 4; i++) {
         hr = D3D11CreateDevice((IDXGIAdapter *)ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, &fls[i], 1, D3D11_SDK_VERSION,
                                &dev, &got, &ctx);
         if (SUCCEEDED(hr) && dev != NULL) {
            break;
         }
         dev = NULL;
         ctx = NULL;
      }
      flname = dev != NULL ? fl_name(got) : "?";
   }
   if (dev == NULL) {
      goto done;
   }
   step = "qi_device1";
   hr = dev->lpVtbl->QueryInterface(dev, &IID_ID3D11Device1, (void **)&d1);
   if (FAILED(hr) || d1 == NULL) {
      goto done;
   }
   step = "open_shared_resource1";
   open_hr = d1->lpVtbl->OpenSharedResource1(d1, (HANDLE)(uintptr_t)handle, &IID_ID3D11Texture2D, (void **)&tex);
   open_done = 1;
   hr = open_hr;

done:
   {
      char open_s[24] = "n/a";
      if (open_done) {
         snprintf(open_s, sizeof(open_s), "0x%08lx", (unsigned long)open_hr);
      }
      printf("STEREOCHILD open=%s step=%s hr=0x%08lx fl=%s\n", open_s, step, (unsigned long)hr, flname);
   }
   if (tex) {
      tex->lpVtbl->Release(tex);
   }
   if (d1) {
      d1->lpVtbl->Release(d1);
   }
   if (ctx) {
      ctx->lpVtbl->Release(ctx);
   }
   if (dev) {
      dev->lpVtbl->Release(dev);
   }
   if (ad) {
      ad->lpVtbl->Release(ad);
   }
   if (factory) {
      factory->lpVtbl->Release(factory);
   }
   return 0;
}

/* modes 枚举时记下的一个输出口：fullscreen 用它挑立体模式与放窗口 */
typedef struct {
   unsigned output;      /* EnumOutputs 的序号 */
   char name[64];        /* 设备名（\\.\DISPLAYn） */
   RECT rc;              /* 桌面矩形 */
   unsigned count;       /* GetDisplayModeList1(B8G8R8A8, STEREO) 的条数（调用失败为 0） */
   unsigned stereo;      /* 其中 Stereo = TRUE 的条数 */
   DXGI_MODE_DESC1 pick; /* 选中的立体模式（has_pick 时有效）：优先宽高等于桌面分辨率的 */
   int has_pick;
} stereo_out_info;

/* 一个输出口的 GetDisplayModeList1(B8G8R8A8_UNORM, DXGI_ENUM_MODES_STEREO)：个数、其中 Stereo = TRUE
 * 的条数与前 8 条打一行； descs 里按"桌面分辨率优先、否则第一条"挑出立体模式留给 fullscreen。
 * 调用的 hr 是数据，不判。 */
static void
stereo_modes_one(IDXGIOutput *out, stereo_out_info *info)
{
   IDXGIOutput1 *out1 = NULL;
   DXGI_MODE_DESC1 *descs = NULL;
   UINT n = 0;
   HRESULT hr = E_NOINTERFACE;

   hr = out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput1, (void **)&out1);
   if (FAILED(hr) || out1 == NULL) {
      printf("D11P-STEREO modes output=%u device=\"%s\" hr=0x%08lx count=n/a (no IDXGIOutput1)\n", info->output,
             info->name, (unsigned long)hr);
      return;
   }
   hr = out1->lpVtbl->GetDisplayModeList1(out1, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ENUM_MODES_STEREO, &n, NULL);
   if (SUCCEEDED(hr) && n != 0u) {
      descs = (DXGI_MODE_DESC1 *)malloc((size_t)n * sizeof(DXGI_MODE_DESC1));
      if (descs != NULL) {
         UINT got = n;
         hr = out1->lpVtbl->GetDisplayModeList1(out1, DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_ENUM_MODES_STEREO, &got,
                                                descs);
         if (FAILED(hr)) {
            free(descs);
            descs = NULL;
         } else {
            n = got;
         }
      }
   }
   info->count = SUCCEEDED(hr) ? n : 0u;
   info->stereo = 0u;
   info->has_pick = 0;
   {
      char first[256];
      size_t len = 0;
      first[0] = 0;
      if (descs != NULL) {
         const unsigned dw = (unsigned)(info->rc.right - info->rc.left);
         const unsigned dh = (unsigned)(info->rc.bottom - info->rc.top);
         unsigned first_stereo = 0u;
         int have_first = 0;
         for (UINT i = 0; i < n; i++) {
            if (descs[i].Stereo) {
               info->stereo++;
               if (!have_first) {
                  first_stereo = i;
                  have_first = 1;
               }
               if (!info->has_pick && descs[i].Width == dw && descs[i].Height == dh) {
                  info->pick = descs[i];
                  info->has_pick = 1;
               }
            }
            if (i < STEREO_FIRST_MODES) {
               int w = snprintf(first + len, sizeof(first) - len, "%s%ux%u@%u/%u%s", len != 0 ? "," : "",
                                (unsigned)descs[i].Width, (unsigned)descs[i].Height,
                                (unsigned)descs[i].RefreshRate.Numerator, (unsigned)descs[i].RefreshRate.Denominator,
                                descs[i].Stereo ? "+s" : "");
               if (w < 0 || (size_t)w >= sizeof(first) - len) {
                  len = sizeof(first) - 1;
                  first[len] = 0;
                  break;
               }
               len += (size_t)w;
            }
         }
         if (!info->has_pick && have_first) {
            info->pick = descs[first_stereo];
            info->has_pick = 1;
         }
      }
      printf("D11P-STEREO modes output=%u device=\"%s\" hr=0x%08lx count=%u stereo=%u first8=%s\n", info->output,
             info->name, (unsigned long)hr, SUCCEEDED(hr) ? n : 0u, info->stereo, len != 0 ? first : "-");
   }
   free(descs);

   /* modes_disabled：同一调用再加 DXGI_ENUM_MODES_DISABLED_STEREO。DXGI 只在系统立体开关打开时随
    * DXGI_ENUM_MODES_STEREO 列出立体模式；加这一位时开关关闭也列出 [SDK: shared/dxgi1_2.h 的
    * DXGI_ENUM_MODES_DISABLED_STEREO]。两行对照可分清"开关关着"与"模式表里本来就没有立体模式"。 */
   {
      const UINT fl = DXGI_ENUM_MODES_STEREO | DXGI_ENUM_MODES_DISABLED_STEREO;
      UINT dn = 0;
      unsigned ds = 0u;
      HRESULT dhr = out1->lpVtbl->GetDisplayModeList1(out1, DXGI_FORMAT_B8G8R8A8_UNORM, fl, &dn, NULL);
      if (SUCCEEDED(dhr) && dn != 0u) {
         DXGI_MODE_DESC1 *dd = (DXGI_MODE_DESC1 *)malloc((size_t)dn * sizeof(DXGI_MODE_DESC1));
         if (dd != NULL) {
            UINT got = dn;
            dhr = out1->lpVtbl->GetDisplayModeList1(out1, DXGI_FORMAT_B8G8R8A8_UNORM, fl, &got, dd);
            if (SUCCEEDED(dhr)) {
               dn = got;
               for (UINT i = 0; i < dn; i++) {
                  ds += dd[i].Stereo ? 1u : 0u;
               }
            }
            free(dd);
         }
      }
      printf("D11P-STEREO modes_disabled output=%u device=\"%s\" hr=0x%08lx count=%u stereo=%u\n", info->output,
             info->name, (unsigned long)dhr, SUCCEEDED(dhr) ? dn : 0u, ds);
   }
   out1->lpVtbl->Release(out1);
}

/* kmt：同一输出口在 dxgkrnl 一层的模式表。按设备名经 D3DKMTOpenAdapterFromGdiDisplayName 取适配器与
 * VidPN 源号，D3DKMTGetDisplayModeList 取全部模式，数 Flags.Stereo 为 1 的条数；再打印该口当前的输出
 * 色彩空间（IDXGIOutput6::GetDesc1），因为 dxgkrnl 在源处于 HDR 时从这张表里去掉立体模式。
 * 只读、不判，状态码是数据。 */
static void
stereo_kmt_one(IDXGIOutput *out, const stereo_out_info *info, const WCHAR *wname)
{
   D3DKMT_OPENADAPTERFROMGDIDISPLAYNAME oa;
   D3DKMT_GETDISPLAYMODELIST gl;
   D3DKMT_DISPLAYMODE *modes = NULL;
   NTSTATUS so;
   NTSTATUS sl = (NTSTATUS)0xC0000001L; /* 没打开适配器时的占位：STATUS_UNSUCCESSFUL */
   unsigned n = 0u;
   unsigned st = 0u;
   int cs = -1;
   IDXGIOutput6 *o6 = NULL;

   memset(&oa, 0, sizeof(oa));
   wcsncpy(oa.DeviceName, wname, (sizeof(oa.DeviceName) / sizeof(oa.DeviceName[0])) - 1u);
   so = D3DKMTOpenAdapterFromGdiDisplayName(&oa);
   if (so == 0) {
      memset(&gl, 0, sizeof(gl));
      gl.hAdapter = oa.hAdapter;
      gl.VidPnSourceId = oa.VidPnSourceId;
      gl.pModeList = NULL;
      sl = D3DKMTGetDisplayModeList(&gl); /* pModeList 为空时只回条数 */
      if (sl == 0 && gl.ModeCount != 0u) {
         const UINT want = gl.ModeCount;
         modes = (D3DKMT_DISPLAYMODE *)calloc(want, sizeof(D3DKMT_DISPLAYMODE));
         if (modes != NULL) {
            gl.pModeList = modes;
            gl.ModeCount = want;
            sl = D3DKMTGetDisplayModeList(&gl);
            if (sl == 0) {
               n = gl.ModeCount;
               for (unsigned i = 0; i < n; i++) {
                  st += modes[i].Flags.Stereo ? 1u : 0u;
               }
            }
         }
      }
      {
         D3DKMT_CLOSEADAPTER ca;
         ca.hAdapter = oa.hAdapter;
         D3DKMTCloseAdapter(&ca);
      }
   }
   if (SUCCEEDED(out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput6, (void **)&o6)) && o6 != NULL) {
      DXGI_OUTPUT_DESC1 d1;
      memset(&d1, 0, sizeof(d1));
      if (SUCCEEDED(o6->lpVtbl->GetDesc1(o6, &d1))) {
         cs = (int)d1.ColorSpace;
      }
      o6->lpVtbl->Release(o6);
   }
   {
      /* 打开适配器失败时没有源号：打 "-"，不与真实的源 0 混淆 */
      char src[16];
      if (so == 0) {
         snprintf(src, sizeof(src), "%u", (unsigned)oa.VidPnSourceId);
      } else {
         snprintf(src, sizeof(src), "-");
      }
      if (cs < 0) {
         printf("D11P-STEREO kmt output=%u device=\"%s\" source=%s open=0x%08lx list=0x%08lx count=%u stereo=%u "
                "colorspace=n/a\n", info->output, info->name, src, (unsigned long)so, (unsigned long)sl, n, st);
      } else {
         printf("D11P-STEREO kmt output=%u device=\"%s\" source=%s open=0x%08lx list=0x%08lx count=%u stereo=%u "
                "colorspace=%d hdr=%d\n", info->output, info->name, src, (unsigned long)so, (unsigned long)sl, n, st,
                cs, cs == (int)DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ? 1 : 0);
      }
   }
   free(modes);
}

/* fullscreen 一项。在有立体模式的输出口上建盖住它的无边框窗口，CreateSwapChainForHwnd 建直接全屏的
 * 立体交换链，左层深灰右层深青呈现 120 帧（不换色），退出全屏。被测调用的 hr 全记进一行；建链失败
 * 是系统给出的回答，这项 SKIP；窗口、视图这类探针自己的基础设施失败才 FAIL。返回 1 = PASS、0 = FAIL、-1 = SKIP（不计）。 */
static int
stereo_fullscreen(ID3D11Device *dev, ID3D11DeviceContext *ctx, const stereo_out_info *info)
{
   HWND hwnd = NULL;
   HBRUSH brush = NULL;
   IDXGIDevice *dxdev = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory *fac = NULL;
   IDXGIFactory2 *fac2 = NULL;
   IDXGISwapChain1 *sc1 = NULL;
   ID3D11Texture2D *bb = NULL;
   ID3D11RenderTargetView *rtv_l = NULL, *rtv_r = NULL;
   HRESULT hr = E_FAIL;
   HRESULT create_hr = E_FAIL;
   HRESULT present_hr = 0;
   HRESULT exitfs_hr = 0;
   const char *step = "factory";
   unsigned frames = 0;
   int ok = 0;
   const unsigned mw = info->pick.Width;
   const unsigned mh = info->pick.Height;
   /* 左层深灰（0.15）、右层深青：两块静止的低对比纯色，不换色（P0 防闪烁规则） */
   const float clr_l[4] = { 0.15f, 0.15f, 0.15f, 1.0f };
   const float clr_r[4] = { 0.10f, 0.25f, 0.25f, 1.0f };

   /* 建窗口之前设 DPI 感知：缩放不是 100% 时桌面矩形是逻辑尺寸，窗口盖不满输出 */
   {
      DWORD gle = 0;
      const int lvl = dpi_aware_per_monitor(&gle);
      if (lvl == 0) {
         printf("    stereo dpi n/a (gle=%lu)\n", (unsigned long)gle);
      }
   }

   /* 窗口类背景刷与左层的深灰接近：窗口出现到进全屏之间不出现白底 */
   {
      WNDCLASSEXA wc;
      HINSTANCE hi = GetModuleHandleA(NULL);
      brush = CreateSolidBrush(RGB(38, 38, 38));
      memset(&wc, 0, sizeof(wc));
      wc.cbSize = sizeof(wc);
      wc.style = CS_OWNDC;
      wc.lpfnWndProc = win_wndproc;
      wc.hInstance = hi;
      wc.hCursor = LoadCursorA(NULL, (LPCSTR)IDC_ARROW);
      wc.hbrBackground = brush;
      wc.lpszClassName = "d3d11probe-stereo";
      RegisterClassExA(&wc); /* 重复注册不算错；CreateWindowEx 的失败才判 */
      hwnd = CreateWindowExA(WS_EX_TOPMOST, "d3d11probe-stereo", "d3d11probe -stereo", WS_POPUP, info->rc.left,
                             info->rc.top, (int)(info->rc.right - info->rc.left), (int)(info->rc.bottom - info->rc.top),
                             NULL, NULL, hi, NULL);
      if (hwnd == NULL) {
         printf("D11P-STEREO fullscreen FAIL step=create_window hr=0x%08lx\n",
                (unsigned long)HRESULT_FROM_WIN32(GetLastError()));
         goto out;
      }
      dc_no_round_corners(hwnd);
      win_show_dark(hwnd);
      win_pump();
   }

   /* 设备 → 适配器 → 工厂 → IDXGIFactory2（-dcomp 同款链） */
   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
   if (SUCCEEDED(hr) && dxdev != NULL) {
      hr = dxdev->lpVtbl->GetAdapter(dxdev, &ad);
   }
   if (SUCCEEDED(hr) && ad != NULL) {
      hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory, (void **)&fac);
   }
   if (SUCCEEDED(hr) && fac != NULL) {
      hr = fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory2, (void **)&fac2);
   }
   if (FAILED(hr) || fac2 == NULL) {
      printf("D11P-STEREO fullscreen FAIL step=%s hr=0x%08lx\n", step, (unsigned long)hr);
      goto out;
   }

   /* 直接全屏的立体交换链：desc1.Stereo = TRUE，尺寸取选中的立体模式；全屏描述给该模式的刷新率。
    * 后备缓冲是两层数组（层 0 左、层 1 右）[SDK: shared/dxgi1_2.h 的 DXGI_SWAP_CHAIN_DESC1.Stereo]。 */
   {
      DXGI_SWAP_CHAIN_DESC1 d1;
      DXGI_SWAP_CHAIN_FULLSCREEN_DESC fd;
      memset(&d1, 0, sizeof(d1));
      memset(&fd, 0, sizeof(fd));
      d1.Width = mw;
      d1.Height = mh;
      d1.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      d1.Stereo = TRUE;
      d1.SampleDesc.Count = 1;
      d1.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
      d1.BufferCount = 2;
      d1.Scaling = DXGI_SCALING_STRETCH;
      d1.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
      d1.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
      fd.RefreshRate = info->pick.RefreshRate;
      fd.ScanlineOrdering = info->pick.ScanlineOrdering; /* 全屏描述的三个字段照选中的立体模式抄：尺寸已是它， */
      fd.Scaling = info->pick.Scaling;                   /* 模式匹配才命中最可能上屏的那一个（帧封装是逐行的） */
      fd.Windowed = FALSE;
      create_hr = fac2->lpVtbl->CreateSwapChainForHwnd(fac2, (IUnknown *)dev, hwnd, &d1, &fd, NULL, &sc1);
   }
   if (FAILED(create_hr) || sc1 == NULL) {
      /* 建不出来也是要记录的回答（系统未进入立体）：这项 SKIP，不计 PASS / FAIL */
      printf("D11P-STEREO fullscreen output=%u device=\"%s\" mode=%ux%u@%u/%u create=0x%08lx present=n/a frames=0/%u SKIP reason=create_failed\n",
             info->output, info->name, mw, mh, (unsigned)info->pick.RefreshRate.Numerator,
             (unsigned)info->pick.RefreshRate.Denominator, (unsigned long)create_hr, STEREO_FS_FRAMES);
      ok = -1;
      goto out;
   }

   /* 后备缓冲是两层数组：左层 0、右层 1 各建一个单层的 RTV */
   step = "get_buffer";
   hr = sc1->lpVtbl->GetBuffer(sc1, 0, &IID_ID3D11Texture2D, (void **)&bb);
   if (SUCCEEDED(hr) && bb != NULL) {
      D3D11_RENDER_TARGET_VIEW_DESC rd;
      memset(&rd, 0, sizeof(rd));
      rd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
      rd.Texture2DArray.MipSlice = 0;
      rd.Texture2DArray.ArraySize = 1;
      step = "create_rtv_left";
      rd.Texture2DArray.FirstArraySlice = 0;
      hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, &rd, &rtv_l);
      if (SUCCEEDED(hr) && rtv_l != NULL) {
         step = "create_rtv_right";
         rd.Texture2DArray.FirstArraySlice = 1;
         hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)bb, &rd, &rtv_r);
      }
   }
   if (FAILED(hr) || rtv_l == NULL || rtv_r == NULL) {
      printf("D11P-STEREO fullscreen FAIL step=%s hr=0x%08lx\n", step, (unsigned long)hr);
      goto out;
   }
   printf("    stereo fullscreen swapchain %ux%u buffers=2 stereo=1 refresh=%u/%u effect=FLIP_SEQUENTIAL\n", mw, mh,
          (unsigned)info->pick.RefreshRate.Numerator, (unsigned)info->pick.RefreshRate.Denominator);
   printf("    stereo picture left=dark gray (0.15,0.15,0.15) right=dark teal (0.10,0.25,0.25), still, no flash\n");

   /* 呈现 120 帧（24 Hz 约 5 秒）：每帧两层各清一次同一颜色，不换色；第一个失败的 hr 记下即停 */
   for (frames = 0; frames < STEREO_FS_FRAMES; frames++) {
      ctx->lpVtbl->ClearRenderTargetView(ctx, rtv_l, clr_l);
      ctx->lpVtbl->ClearRenderTargetView(ctx, rtv_r, clr_r);
      const HRESULT phr = ((IDXGISwapChain *)sc1)->lpVtbl->Present((IDXGISwapChain *)sc1, 1, 0);
      if (FAILED(phr)) {
         present_hr = phr;
         break;
      }
      win_pump();
   }
   if (frames == STEREO_FS_FRAMES) {
      present_hr = 0; /* 全部成功：present 打 0x0 */
   }
   exitfs_hr = ((IDXGISwapChain *)sc1)->lpVtbl->SetFullscreenState((IDXGISwapChain *)sc1, FALSE, NULL);
   win_pump();
   printf("D11P-STEREO fullscreen output=%u device=\"%s\" mode=%ux%u@%u/%u create=0x%08lx present=0x%08lx frames=%u/%u exit_fs=0x%08lx\n",
          info->output, info->name, mw, mh, (unsigned)info->pick.RefreshRate.Numerator,
          (unsigned)info->pick.RefreshRate.Denominator, (unsigned long)create_hr, (unsigned long)present_hr, frames,
          STEREO_FS_FRAMES, (unsigned long)exitfs_hr);
   ok = 1;

out:
   if (hwnd != NULL) {
      win_retire(hwnd); /* 至少显示 1 秒，先隐藏再释放交换链：窗口不退回白底 */
      DestroyWindow(hwnd);
      win_pump();
   }
   FL_REL(rtv_l);
   FL_REL(rtv_r);
   FL_REL(bb);
   FL_REL(sc1);
   FL_REL(fac2);
   FL_REL(fac);
   FL_REL(ad);
   FL_REL(dxdev);
   if (brush != NULL) {
      DeleteObject(brush);
   }
   return ok;
}

/* array_share 一项：建两层数组纹理（64x64 B8G8R8A8，RT|SRV，MISC_SHARED | MISC_SHARED_NTHANDLE），
 * 取 NT 句柄交子进程打开。两个 hr（建纹理、子进程打开）只记录：核的是 WDDM 1.2 要求的两层
 * 纹理数组跨进程共享在现包上能不能打开。返回 1 = 执行完（PASS）、0 = 探针基础设施失败（FAIL）。 */
static int
stereo_array_share(ID3D11Device *dev, const LUID *luid)
{
   ID3D11Texture2D *tex = NULL;
   HANDLE sh = NULL;
   HRESULT create_hr, handle_hr = 0;
   char open[24] = "n/a";
   char note[96] = "";
   int ok = 1;

   D3D11_TEXTURE2D_DESC td;
   memset(&td, 0, sizeof(td));
   td.Width = RT_SIZE;
   td.Height = RT_SIZE;
   td.MipLevels = 1;
   td.ArraySize = 2; /* 两层：左视图层 0、右视图层 1 的同款布局 */
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED | D3D11_RESOURCE_MISC_SHARED_NTHANDLE;
   create_hr = dev->lpVtbl->CreateTexture2D(dev, &td, NULL, &tex);
   if (FAILED(create_hr) || tex == NULL) {
      snprintf(note, sizeof(note), " (texture not created; open not tried)");
      goto print;
   }
   {
      IDXGIResource1 *res1 = NULL;
      handle_hr = tex->lpVtbl->QueryInterface(tex, &IID_IDXGIResource1, (void **)&res1);
      if (SUCCEEDED(handle_hr) && res1 != NULL) {
         SECURITY_ATTRIBUTES sa; /* 可继承：CreateProcess(bInheritHandles=TRUE) 继承保值（-share 同法） */
         memset(&sa, 0, sizeof(sa));
         sa.nLength = sizeof(sa);
         sa.bInheritHandle = TRUE;
         handle_hr = res1->lpVtbl->CreateSharedHandle(res1, &sa, DXGI_SHARED_RESOURCE_READ | DXGI_SHARED_RESOURCE_WRITE,
                                                    NULL, &sh);
         res1->lpVtbl->Release(res1);
      }
   }
   if (FAILED(handle_hr) || sh == NULL) {
      snprintf(note, sizeof(note), " (no NT shared handle; open not tried)");
      goto print;
   }
   {
      char args[200];
      char cout[4096];
      int timed_out = 0;
      DWORD gle = 0, code = 0;
      snprintf(args, sizeof(args), "-stereochild 0x%llx 0x%x:0x%x", (unsigned long long)(uintptr_t)sh,
               (unsigned)(DWORD)luid->HighPart, (unsigned)(DWORD)luid->LowPart);
      const int rc = spawn_child(args, sh, cout, sizeof(cout), &code, &timed_out, &gle, 0);
      const char *key = reprint_child(cout, "STEREOCHILD ");
      if (rc < 0) {
         snprintf(note, sizeof(note), " (spawn_child failed gle=%lu)", (unsigned long)gle);
         ok = 0; /* 管道 / 进程起不来是探针自己的基础设施失败 */
      } else if (timed_out) {
         snprintf(note, sizeof(note), " (child past its deadline; terminated)");
         ok = 0;
      } else if (key == NULL) {
         snprintf(note, sizeof(note), " (child exit=0x%lx without a key line)", (unsigned long)code);
         ok = 0;
      } else {
         char keyline[256];
         size_t kl = 0;
         while (key[kl] && key[kl] != '\n' && kl < sizeof(keyline) - 1) {
            keyline[kl] = key[kl];
            kl++;
         }
         keyline[kl] = 0;
         share_kv(keyline, "open", open, sizeof(open), "n/a");
      }
   }
print:
   {
      char handle_s[24] = "n/a";
      if (SUCCEEDED(create_hr) && tex != NULL) {
         snprintf(handle_s, sizeof(handle_s), "0x%08lx", (unsigned long)handle_hr);
      }
      printf("D11P-STEREO array_share create=0x%08lx handle=%s open=%s%s\n", (unsigned long)create_hr, handle_s,
             open, note);
   }
   if (sh != NULL) {
      CloseHandle(sh); /* NT 句柄归调用方关 */
   }
   if (tex != NULL) {
      tex->lpVtbl->Release(tex);
   }
   return ok;
}

/* -stereo 的编排：windowed_enabled → modes → array_share →（带 -fullscreen 时）fullscreen。
 * ad / dev / ctx 是主流程选中的适配器与建好的设备（查询不开窗口、不上屏）。 */
static void
run_stereo(IDXGIAdapter1 *ad, ID3D11Device *dev, ID3D11DeviceContext *ctx, const LUID *luid)
{
   stereo_out_info outs[STEREO_MAX_OUTPUTS];
   unsigned nouts = 0;

   memset(outs, 0, sizeof(outs));

   /* windowed_enabled：IsWindowedStereoEnabled 是系统级开关，任一 IDXGIFactory2 都行；
    * 经设备的工厂取（-dcomp 同款链），取不到工厂是探针基础设施失败 */
   {
      IDXGIDevice *dxdev = NULL;
      IDXGIAdapter *a = NULL;
      IDXGIFactory *fac = NULL;
      IDXGIFactory2 *fac2 = NULL;
      HRESULT hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&dxdev);
      if (SUCCEEDED(hr) && dxdev != NULL) {
         hr = dxdev->lpVtbl->GetAdapter(dxdev, &a);
      }
      if (SUCCEEDED(hr) && a != NULL) {
         hr = a->lpVtbl->GetParent(a, &IID_IDXGIFactory, (void **)&fac);
      }
      if (SUCCEEDED(hr) && fac != NULL) {
         hr = fac->lpVtbl->QueryInterface(fac, &IID_IDXGIFactory2, (void **)&fac2);
      }
      if (FAILED(hr) || fac2 == NULL) {
         printf("D11P-STEREO windowed_enabled FAIL step=qi_factory2 hr=0x%08lx\n", (unsigned long)hr);
         count(0, "stereo_windowed");
      } else {
         const BOOL we = fac2->lpVtbl->IsWindowedStereoEnabled(fac2);
         printf("D11P-STEREO windowed_enabled value=%d\n", we ? 1 : 0);
         count(1, "stereo_windowed");
      }
      FL_REL(fac2);
      FL_REL(fac);
      FL_REL(a);
      FL_REL(dxdev);
   }

   /* modes：逐个输出口打 GetDisplayModeList1(B8G8R8A8_UNORM, DXGI_ENUM_MODES_STEREO) 的个数与前 8 条；
    * 随后同一口的 modes_disabled（再加 DISABLED_STEREO）与 kmt（dxgkrnl 一层的模式表）各一行 */
   for (UINT i = 0; i < STEREO_MAX_OUTPUTS; i++) {
      IDXGIOutput *out = NULL;
      DXGI_OUTPUT_DESC od;
      if (FAILED(ad->lpVtbl->EnumOutputs(ad, i, &out)) || out == NULL) {
         break;
      }
      memset(&od, 0, sizeof(od));
      out->lpVtbl->GetDesc(out, &od);
      outs[nouts].output = i;
      wdesc_to_utf8(od.DeviceName, outs[nouts].name, sizeof(outs[nouts].name));
      outs[nouts].rc = od.DesktopCoordinates;
      stereo_modes_one(out, &outs[nouts]);
      stereo_kmt_one(out, &outs[nouts], od.DeviceName);
      out->lpVtbl->Release(out);
      nouts++;
   }
   if (nouts == 0u) {
      /* 只渲染适配器（WARP、板上的核验参照）没有输出口：没有可枚举的模式，这项按 SKIP 计，不算失败 */
      printf("D11P-STEREO modes outputs=0 (the selected adapter has no outputs) SKIP reason=no_outputs\n");
      count_skip("stereo_modes");
   } else {
      count(1, "stereo_modes");
   }

   count(stereo_array_share(dev, luid), "stereo_array_share");

   /* fullscreen：只在带 -fullscreen 时运行。挑第一个有立体模式（Stereo = TRUE）的输出口；
    * 没有任何一个口有立体模式时记 SKIP，不算失败 */
   if (g_stereo_fullscreen) {
      const stereo_out_info *pick = NULL;
      for (unsigned i = 0; i < nouts; i++) {
         if (outs[i].has_pick) {
            pick = &outs[i];
            break;
         }
      }
      if (pick == NULL) {
         printf("D11P-STEREO fullscreen SKIP reason=no_stereo_modes\n");
         count_skip("stereo_fullscreen");
      } else {
         const int fs = stereo_fullscreen(dev, ctx, pick);
         if (fs < 0) {
            count_skip("stereo_fullscreen");
         } else {
            count(fs, "stereo_fullscreen");
         }
      }
   }
}

static void
print_session(void)
{
   DWORD sess = 0;
   char ws[64] = "?", desk[64] = "?";
   USEROBJECTFLAGS uof;
   ProcessIdToSessionId(GetCurrentProcessId(), &sess); /* 按进程号取会话；原传线程号时恒打 session 0 */
   if (GetProcessWindowStation() != NULL) {
      GetUserObjectInformationA(GetProcessWindowStation(), UOI_NAME, ws, (DWORD)sizeof(ws), NULL);
      memset(&uof, 0, sizeof(uof));
      GetUserObjectInformationA(GetProcessWindowStation(), UOI_FLAGS, &uof, (DWORD)sizeof(uof), NULL);
      GetUserObjectInformationA(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, desk, (DWORD)sizeof(desk), NULL);
      printf("    session %lu, window station '%s' (%s), desktop '%s'\n", (unsigned long)sess, ws,
             (uof.dwFlags & WSF_VISIBLE) ? "interactive" : "NON-interactive", desk);
   }
}

static void
usage(void)
{
   printf("d3d11probe %s\n"
          "usage: d3d11probe [-luid <hi>:<lo>] [-umd <dll>] [-x3] [-hang [timeout ms]] [-share [-share-loops N]] [-sharex [-sharexfl <fl>]]\n"
          "                  [-window [frames] [holdsec] [-winsize WxH] [-10bit] [-winhang [N]]] [-donotwait] [-d2dtext] [-appsel]\n"
          "                  [-fl10] [-fl101 [-ms16]] [-swdll <dll>] [-dcomp [frames] [holdsec]] [-gs] [-so] [-query]\n"
          "                  [-presentcaps] [-d3d111] [-dflip] [-hwfq [-cancel]] [-vrr [-seconds S]]\n"
          "                  [-pdur [-seconds S]]\n"
          "                  [-oneframe] [-mpo [-display N] [-size WxH] [-seconds S]\n"
          "                  [-hold H] [-scaled]] [-mpoyuv [-display N] [-size WxH] [-seconds S] [-hold H]\n"
          "                  [-scaled] [-fmt nv12|yuy2] [-cs N]] [-dswap [-display N] [-seconds S] [-slices N]\n"
          "                  [-cs 6|7|8] [-scaled]] [-hdr10 [-display N] [-hold H]] [-longwin S] [-fsfront]\n"
          "                  [-wsicaps [-size WxH]] [-stereo [-fullscreen]] [-rotate] [-warp]\n"
          "                  [-agedevict [-agedtarget 750..950] [-agedmib 64..8192]]\n"
          "                  [-selftest-crash] [-t <timeout ms>] [-h]\n"
          "  -luid   pick the adapter by LUID (hex, optional 0x, e.g. 0:9e2d); default: adapter type first\n"
          "          (indirect display devices and adapters without render support are excluded), then\n"
          "          Description contains RK3588 and VendorId=0x50434b52; the lowest index wins\n"
          "  -warp   (v1.13) pick the Microsoft Basic Render Driver adapter (vendor 0x1414 device 0x008c; the last one\n"
          "          when several are listed, as on the board), same as its -luid; any mode that selects an adapter;\n"
          "          not with -luid / -swdll / -appsel.\n"
          "  -umd    load a d3d10umd UMD DLL and exercise the OpenAdapter10_2 handshake in-process (PC smoke, no registry)\n"
          "  -x3     set RK_X3=1 in this process (board: X3 smoke in the UMD's CreateDevice);\n"
          "          with -umd also drives a fabricated CreateDevice with zeroed callback tables\n"
          "  -hang   GPU-hang criteria for T10 (hang_removed / hang_recover) + hang_alloc (S8-26): PS loop bounded\n"
          "          by the constant buffer (0xFFFFFFFF) so VidSch must TDR it; draw -> Flush -> hang_alloc (create a\n"
          "          64 KiB DYNAMIC vertex buffer + Map(WRITE_DISCARD) + Unmap, timed: < 500 ms PASS, else FAIL with\n"
          "          the elapsed time -- positive evidence for S8-24 'new BO no longer waits for the paging fence') ->\n"
          "          poll GetDeviceRemovedReason for <timeout ms> (default %u; each round: clear+Flush, EVENT GetData,\n"
          "          Map(DO_NOT_WAIT)), then recreate a FL 10_0 device and rerun clear_readback. NEVER run this on a\n"
          "          desktop PC (it TDRs the local GPU); board use only. Do not combine with RK_D3D10_SW=1 (softpipe\n"
          "          spins on the CPU).\n"
          "  -share  two-process shared-texture criteria (S8-20a, T12): share_legacy (MISC_SHARED +\n"
          "          IDXGIResource::GetSharedHandle, handle value passed on the child command line) then share_nt\n"
          "          (MISC_SHARED|SHARED_NTHANDLE + IDXGIResource1::CreateSharedHandle, inheritable NT handle).\n"
          "          Parent draws a 4-quadrant pattern (clear + copy regions, no shaders) on a 64x64 B8G8R8A8\n"
          "          RT|SRV texture, waits for the GPU (EVENT query, staging fallback), then a child process\n"
          "          (same-LUID adapter, own FL 11_1..10_0 device) opens it (OpenSharedResource(1)), reads back\n"
          "          via staging and compares every pixel. Child lines reprinted with a 'child:' prefix; a hung\n"
          "          child is terminated after t/2-2000 ms. Runs INSTEAD of the default suite. PC: both items\n"
          "          must PASS on NVIDIA and WARP (proves the program); board: records the current failure step.\n"
          "  -share-loops N  (S8-22, with -share) the child opens/closes the shared texture N times (default 1 =\n"
          "          v1.3 behavior; each close is followed by a context Flush so the runtime's deferred destruction\n"
          "          really reaches DestroyResource), readback + compare only on the last open; progress every 100, first open\n"
          "          failure stops it and is reported with iter=<n>. Board: 1000 loops check that the runtime\n"
          "          recycles the borrowed BO's AUTO_VA when the opened-side handle is closed.\n"
          "  -sharex (v1.32, D3D-RES-SHR.T1) extended resource sharing criteria: prints ExtendedResourceSharing=<0|1>\n"
          "          (CheckFeatureSupport D3D11_OPTIONS; 0 -> the extended items SKIP), then one cross-process item per\n"
          "          combo: sharex_base (guaranteed combo, legacy handle) / sharex_base_nt (NT handle) / sharex_mips /\n"
          "          sharex_array / sharex_mips_array / sharex_fmt_<fmt> (every non-YUV extended format) / sharex_uav /\n"
          "          sharex_genmips / sharex_nobind, sharex_buffer (INFO only: create / GetSharedHandle / child-open\n"
          "          answers for a MISC_SHARED buffer) and sharex_reject_<x> (depth-stencil / msaa / resource-clamp /\n"
          "          mappable usage / texturecube; expected to fail creating, the HRESULT is recorded). Each judged item\n"
          "          builds a 64x64 texture with a known pattern per subresource, verifies it on the parent, then hands\n"
          "          the shared handle to a child process which opens, stages and compares every subresource (genmips:\n"
          "          mips >= 1 are compared via FNV-1a hashes of the parent's GenerateMips output). FAIL lines carry the\n"
          "          step (create/handle/open/stage/compare), the subresource number and the HRESULT or first bad pixel.\n"
          "          No window. Runs INSTEAD of the default suite; only -warp / -luid / -t combine with it.\n"
          "  -sharexfl <fl> (D3D-RES-SHR.T4, with -sharex) build the device at exactly this feature level\n"
          "          (10_0 / 10_1 / 11_0 / 11_1) instead of trying 11_1 first; used to reproduce the 10_1\n"
          "          answers of the shared-resource items on the PC (WARP reports 11_1 by default).\n"
          "  -displayable (v1.34, KMD-LC-CAPS.T4) displayable-allocation criteria: disp_caps prints\n"
          "          DisplayableTexture=<0|1> and SharedResourceTier=<n> from CheckFeatureSupport\n"
          "          (D3D11_FEATURE_DISPLAYABLE); then one item per format (disp_b8g8r8a8 / disp_r16g16f /\n"
          "          disp_r10g10a2): a 64x64 SHARED|SHARED_NTHANDLE|SHARED_DISPLAYABLE render-target texture\n"
          "          is created on the main device, its NT shared handle is opened by a second same-LUID\n"
          "          device (OpenSharedResource1), cleared to a format-specific known color and compared\n"
          "          pixel by pixel from a staging readback (tolerance +-1 LSB). FAIL lines carry the step\n"
          "          (create/handle/open_device/qi_device1/open/rtv/clear/wait/readback) and the HRESULT or\n"
          "          the first bad pixel. The three items SKIP when DisplayableTexture=0. No window, nothing\n"
          "          on screen. Runs INSTEAD of the default suite; only -warp / -luid / -t combine with it.\n"
          "  -window [frames] [holdsec]  (S8-22, T11 step 1) open a 256x256 topmost window at (64,64), create a BitBlt-model\n"
          "          swapchain (B8G8R8A8, 2 buffers, DISCARD) on the selected adapter; each frame: new clear\n"
          "          color + T9a full-screen triangle drawn into the top-left quarter viewport + Present(1,0)\n"
          "          (default %u frames); per-frame hr is printed, a failure stops early. After the last frame\n"
          "          and DwmFlush the two points (top-left quarter center = triangle color, bottom-right quarter\n"
          "          center = clear color, both taken from the last frame, +-4) are read from the SCREEN dc and\n"
          "          must match: window_frames PASSes only then (v1.25). The window is then kept for <holdsec>\n"
          "          (default 5 s) for Linkr screenshots; GDI pixel readbacks via GetDC(hwnd) are printed as\n"
          "          reference only (the BitBlt path updates that bitmap, the GPU copy path may not). Items:\n"
          "          window_create / swapchain / window_frames. Then (S8-33)\n"
          "          the same window drawing is repeated with a FLIP_SEQUENTIAL and a FLIP_DISCARD swapchain\n"
          "          (items win_flip_seq / win_flip_disc, each held for <holdsec>); after the last frame and\n"
          "          DwmFlush the two points are read from the SCREEN dc and must match the colors above (+-4).\n"
          "          (v1.22, S13-14) each item prints a 'present_cpu' line before its TEST line: count, average and\n"
          "          maximum of the wall time spent inside each Present call on this thread (QPC), and the real client\n"
          "          size. Runs INSTEAD of the default suite.\n"
          "          Picture: each window shows one slow gradient (background green to magenta, triangle magenta to\n"
          "          green-cyan); no flashing.\n"
          "          (v1.23, flash-safe) the color sweep moves at most 1/29 of its range per frame (with fewer frames only\n"
          "          its last part is drawn; the last frame keeps the colors above); every window stays >= 1 s and is\n"
          "          hidden before its swapchain is released, so it never falls back to a blank white client area.\n"
          "          (v1.24) each window is already dark gray (64,64,64) when it appears, until its first frame.\n"
          "  -winsize WxH  (v1.22, with -window or -longwin) client area, swapchain and viewports (16..8192 each,\n"
          "          default 256x256). The window may exceed the screen: its maximum track size is raised so the\n"
          "          client area keeps the requested size.\n"
          "  -10bit  (v1.27, with -window) the BitBlt-model item's backbuffer is DXGI_FORMAT_R10G10B10A2_UNORM\n"
          "          instead of B8G8R8A8 (the 10-bit depth ANGLE asks for on the board); the two flip items keep\n"
          "          8-bit. Picture and criteria unchanged; the item's screen-pixel expectations go through the\n"
          "          10-to-8-bit rule (v10 = round(v*1023), v8 = round(v10*255/1023), same rule as the UMD's CPU\n"
          "          readback), tolerance stays +-4. A one-line self-check of that conversion (triangle and\n"
          "          background colors) is printed first; it does not change the pass count.\n"
          "  -winhang [N]  (with -window; board only, not with -warp) hardware-scheduling recovery check: the BitBlt-model\n"
          "          item presents N frames as usual (default 60, N must be below the frame count); frame N+1 draws\n"
          "          its triangle, then a second triangle with the -hang pixel shader (loop bound 0xFFFFFFFF) at the\n"
          "          same place in the same color, then Present; the remaining frames follow at the normal pace.\n"
          "          After each of these frames GetDeviceRemovedReason is read. If the device is removed (or a\n"
          "          Present fails) one line gives the frame, the hr and the reason, frames stop and the window\n"
          "          keeps its last frame; window_frames, win_flip_seq and win_flip_disc then SKIP. An EVENT query\n"
          "          follows the hung frame's Present; when it completes or the removal is seen, one line gives the\n"
          "          recovery time (ms since that Present was called) and the longest Present in between. If all\n"
          "          frames are presented before recovery, the probe keeps polling every 50 ms after the last\n"
          "          frame, up to 10000 ms after the hung frame's Present.\n"
          "          Item win_hang: PASS if recovery took at most 10000 ms and the outcome is either 'removed'\n"
          "          (reason DXGI_ERROR_DEVICE_HUNG / _RESET / _REMOVED) or 'continued' (device not removed, every\n"
          "          later frame presented and the last frame found on screen, so later frames were not dropped).\n"
          "          The line 'win_hang result:' gives outcome=, recover_ms=, max_present_ms= and how many frames\n"
          "          were presented after the hang. The watchdog gets the -hang timeout + 30 s extra; exit code 4\n"
          "          without a 'win_hang result:' line means the probe stayed stuck (no recovery).\n"
          "          Picture: the same 256x256 window and slow gradient as -window; at the hang the window may stop\n"
          "          on its last frame (the hung frame is drawn in the colors of a normal frame), then the slow\n"
          "          gradient resumes, or the window stays still until it closes. No flashing.\n"
          "  -donotwait  (S8-33, E196) Map(READ, DO_NOT_WAIT) criterion: heavy GPU work -> Flush -> CopyResource to\n"
          "          staging -> first Map(DO_NOT_WAIT) must be S_OK or WAS_STILL_DRAWING and return in < 250 ms,\n"
          "          polling must reach success with correct pixels; a plain blocking Map(READ) must also wait\n"
          "          and read correct pixels. Item: donotwait. Runs INSTEAD of the default suite.\n"
          "  -d2dtext  (S8-45, 28 E200) D2D / DirectWrite text-chain criteria: creates a second device with\n"
          "          BGRA_SUPPORT on the selected adapter, then 14 items: d2d_device; 6 isolated items on the\n"
          "          main device (d2d_a8_upload: A8_UNORM full + sub-box UpdateSubresource readback; d2d_a8_sample:\n"
          "          A8 SRV sampled via Texture2D.Load(.a); d2d_buf_load: R8_UINT typed-buffer upload + Buffer.Load\n"
          "          readback; d2d_blend: (ONE,INV_SRC_ALPHA) premultiplied half-white -> 0x80; d2d_dualsrc:\n"
          "          dual-output PS + (SRC1_ALPHA,INV_SRC1_ALPHA) -> 0x80; v1.8 d2d_int_attr: R16G16_SINT\n"
          "          positions + R32_SINT per-instance value through int VS inputs -> 0x80, the D2D text VS\n"
          "          input-layout shape); and 7 real D2D items (d2d_gray / d2d_clear / d2d_icon:\n"
          "          DirectWrite draws mixed CJK+Latin grayscale, ClearType and a Segoe MDL2 power glyph into an\n"
          "          offscreen bitmap, readback requires >= 150 non-background pixels in the text area and a\n"
          "          clean empty strip; v1.28 adds d2d_bold / d2d_italic (weight 700 / italic style) and\n"
          "          d2d_emoji: Segoe UI Emoji U+1F600 U+1F44D U+2764 with ENABLE_COLOR_FONT, judged also on\n"
          "          colored pixels; d2d_warpdiff: the same 6-band scene drawn on this device and on a\n"
          "          D3D_DRIVER_TYPE_WARP BGRA device, pixel-wise per-channel compared, tol 2, at most 1/400\n"
          "          of the image may differ, diff box and sample pixels printed on failure). No window at any\n"
          "          time, session 0 OK. Shader items SKIP without d3dcompiler_47.dll; the D2D items SKIP\n"
          "          without d2d1.dll / dwrite.dll. Runs INSTEAD of the default suite.\n"
          "  -appsel  (v1.9, S8-46) which adapter / UMD do typical app-style device creations end up on? Lists\n"
          "          (no device): process build vs native machine, every EnumAdapters1 adapter (DXGI_ADAPTER_DESC3,\n"
          "          CheckInterfaceSupport UMD version, D3DKMT adapter type / WDDM version / UMD paths, UMD file PE\n"
          "          machine incl. ARM64X/ARM64EC + file version, outputs), EnumAdapterByGpuPreference orders, the\n"
          "          DXGI adapter cache (HKLM\\SOFTWARE\\Microsoft\\DirectX) and UserGpuPreferences; then one child\n"
          "          process per item (-appsel-one <n>): D3D11CreateDevice(NULL, HARDWARE) x FL sets def / 111-100 /\n"
          "          110 / 100 / 111-91 x flags 0 / bgra / video, a WARP control, D3D12CreateDevice(NULL, 11_0), and per\n"
          "          adapter UNKNOWN with 111-91+bgra and 110. One grep-able 'APPSEL n=...' line per item (hr, FL,\n"
          "          device LUID / aN, umd= / warp= loaded, newly loaded modules), then APPSEL-SUMMARY + RESULT\n"
          "          (pass = items that ran, fail = crashed / timed-out children). No window; session 0 or 1. Runs\n"
          "          INSTEAD of the default suite.\n"
          "  -fl10   (v1.8) create the main device (and the -d2dtext BGRA device) at FL 10_0 only, like the\n"
          "          board's Mali; combinable with any mode.\n"
          "  -fl101  (v1.10, S8-49) feature level 10_1 criteria: fl101_dev_101 ({10_1} must give 10_1, the device used\n"
          "          below), fl101_dev_list ({11_0,10_1,10_0} >= 10_1), fl101_msaa_caps (4x levels of 8 formats),\n"
          "          fl101_indep_blend (2 RTs, different blend states), fl101_cube_array (TextureCubeArray, 2 cubes),\n"
          "          fl101_gather4 (+ offset), fl101_lod (CalculateLevelOfDetail = 2.0), fl101_ms_depth (4x depth\n"
          "          texture read per sample through an SRV), fl101_sampleinfo (Texture2DMS sample count + positions =\n"
          "          D3D standard 4x), fl101_raster_ms (render-target sample count / positions on a 4x RT +\n"
          "          ResolveSubresource). Shaders are *_4_1. Runs INSTEAD of the default suite.\n"
          "  -ms16   (v1.59, with -fl101) two more items at 16 samples: fl101_sampleinfo16 and fl101_raster_ms16, the\n"
          "          same criteria on a 16-wide target with the D3D standard 16x positions; each first prints the 16x\n"
          "          quality levels of R8G8B8A8_UNORM and FAILs when they are 0. The 4x items are unchanged.\n"
          "  -gs     (v1.13, S10-7) geometry shader criteria on the main device (gs_4_0 / vs_4_0 / ps_4_0, 64x64 RT\n"
          "          readback): gs_passthru (triangle in, triangle out, scaled x2), gs_point_sprite (4 points -> 4 quads\n"
          "          in one draw), gs_restart (one point -> two strips split by RestartStrip, the gap stays empty),\n"
          "          gs_cull (primitives with alpha 0 emit 0 vertices, their quadrants stay empty), gs_primid (color from\n"
          "          SV_PrimitiveID, 8 triangles), gs_adjacency (TRIANGLELIST_ADJ, the GS draws both the primitive and\n"
          "          the triangle of its adjacent vertices), gs_streamout / gs_so_vs (CreateGeometryShaderWithStreamOutput\n"
          "          from GS / from VS bytecode, the latter is how ANGLE builds transform feedback +\n"
          "          SO_STATISTICS query: buffer contents, written = needed = 2, rasterized at the same time),\n"
          "          gs_max_output (one point -> 256-vertex strip = 1024 scalars). v1.16 (S10-13) adds seven more:\n"
          "          gs_indexed (DrawIndexed 16-bit, start 2, base vertex -1, decoy rows), gs_indexed_strip16/32\n"
          "          (indexed triangle strip with a cut index, CULL_BACK: parity restarts after the cut), gs_instanced\n"
          "          (DrawInstanced x2, per-instance data, start instance 1, SV_PrimitiveID restarts per instance),\n"
          "          gs_indexed_instanced (DrawIndexedInstanced x2 with the variable-output gs_cull),\n"
          "          gs_drawauto (VS stream-out then DrawAuto through the scaling GS), gs_big (32 draws x 60000\n"
          "          vertices, forcing a mid-frame geometry-shader heap batch switch, 32 markers checked). v1.17\n"
          "          (S10-20) adds gs_adj_nogs (TRIANGLELIST_ADJ with only VS + PS: v0/v2/v4 must draw, the\n"
          "          triangles made of the adjacency vertices must not). v1.18 (S10-24) adds gs_so_dynamic (a GS\n"
          "          whose output count varies per input, written through stream output: 18 vertices checked float\n"
          "          by float, tail sentinels, SO_STATISTICS written = needed = 6) and gs_adj_strip_restart\n"
          "          (indexed TRIANGLESTRIP_ADJ with a restart index in the middle: both strips must draw, the gap\n"
          "          between them must stay empty). A failed Create* is a FAIL with its\n"
          "          hr and the next item still runs. Runs INSTEAD of the default suite.\n"
          "  -so     (v1.14, S10-8) stream output without a geometry shader (CreateGeometryShaderWithStreamOutput from\n"
          "          VS bytecode, SV_Position + COLOR0, 32 B/vertex) on the main device; checks the buffer (sentinels\n"
          "          where nothing may be written), SO_STATISTICS and SO_OVERFLOW_PREDICATE: so_overflow (128 B buffer,\n"
          "          2 triangles: written 1, needed 2, overflow), so_append (rebind with offset -1 and a clear between\n"
          "          two draws), so_offset (bind at byte 64), so_instanced (2 instances, SV_InstanceID), so_indexed\n"
          "          (start index 1, base vertex 1, shuffled indices), so_strip (strip split into a list, odd triangle\n"
          "          reordered), so_strip_cut (indexed strip with a 0xFFFF restart); v1.15 (S10-16) adds three\n"
          "          write-then-draw items that only read back the render target: so_draw_now (draw the stream output\n"
          "          buffer as a vertex buffer in the same frame), so_draw_frames (3 frames x 4 ping-pong steps),\n"
          "          so_drawauto (DrawAuto after an append, then with an IA offset). Runs INSTEAD of the default suite.\n"
          "  -query  (v1.18, S10-23) query and predication criteria on the main device, one line per item\n"
          "          (TEST <name> PASS|FAIL with the measured value on the same line): query_occl (a quad covering\n"
          "          exactly 32x32 = 1024 pixels of a 64x64 target, an OCCLUSION count must equal 1024 exactly, the\n"
          "          pixels are read back too), query_occl_pred (OCCLUSION_PREDICATE TRUE after a draw, FALSE for a\n"
          "          Begin/End with no draw), query_pred_true / query_pred_false (SetPredication with\n"
          "          PredicateValue = FALSE: the draw runs when the predicate is TRUE and must leave no pixel when it\n"
          "          is FALSE), query_timestamp (TIMESTAMP_DISJOINT Frequency != 0, Disjoint FALSE, two TIMESTAMPs\n"
          "          increasing over 512 draws, GPU time within one order of magnitude of the QPC wall time),\n"
          "          query_pipeline (PIPELINE_STATISTICS for a non-indexed Draw(6): IAVertices = 6, IAPrimitives = 2,\n"
          "          VSInvocations = 6 exact, PSInvocations >= 1024, CInvocations >= 2), query_occl_stats (an\n"
          "          occlusion query and PIPELINE_STATISTICS overlapping on one draw: the occlusion count covers its\n"
          "          own two segments >= 2048 and the statistics PSInvocations >= 1024, the channel returns to the\n"
          "          earlier query when the later ends), query_donotflush\n"
          "          (GetData(D3D11_ASYNC_GETDATA_DONOTFLUSH) returns S_FALSE before anything is submitted and S_OK\n"
          "          after Flush; needs no shader). Runs INSTEAD of the default suite.\n"
          "  -offer  (v1.19, S12-4) DXGI offer / reclaim probe on the main device, FL 10_1 only (the board UMD's\n"
          "          interface), one line per case: offer2_basic (IDXGIDevice2, pDiscarded), offer1_basic\n"
          "          (IDXGIDevice4, three-state result), offer1_decommit (ALLOW_DECOMMIT), offer2_mapped /\n"
          "          offer2_immutable (negative cases, the HRESULT is recorded), offer2_pressure (only with\n"
          "          -pressure). 2048x2048 B8G8R8A8 textures (16 MiB) with a deterministic pattern; discarded or\n"
          "          NOT_COMMITTED resources are rewritten before the readback. Columns: offer / reclaim HRESULT,\n"
          "          discarded, result, readback=match|mismatch|rewrite-ok|rewrite-mismatch|readback-failed|skipped.\n"
          "          TEST offer_ran = the probe itself ran (not that offer is supported); observations never fail\n"
          "          the run. Runs INSTEAD of the default suite. PC: -warp.\n"
          "  -pressure <MiB>  (v1.19, with -offer) allocate ceil(MiB/16) 16 MiB render targets after offering one\n"
          "          pattern texture, clear them, then reclaim and read back. 0..4096, default 0.\n"
          "  -swdll <dll>  (v1.10) create the devices with D3D_DRIVER_TYPE_SOFTWARE on this UMD DLL (PC: the x64\n"
          "          d3d10umd under the real D3D11 runtime; sets RK_D3D10_SW=1 if unset). Default suite, -d2dtext,\n"
          "          -fl101, -gs, -so, -query, -offer or -d3d111 only (v1.28 lets the last two use it);\n"
          "          MSAA items of -fl101 SKIP when the software screen reports no 4x MSAA.\n"
          "  -dcomp [frames] [holdsec]  (v1.11, S8-51) three swapchain kinds on a BGRA_SUPPORT device of the selected\n"
          "          adapter, each in its own 256x256 topmost window at (64,64): dcomp_composition\n"
          "          (CreateSwapChainForComposition FLIP_SEQUENTIAL + DirectComposition target/visual, as Chromium does),\n"
          "          dcomp_hwnd_flip (hwnd FLIP_SEQUENTIAL), dcomp_hwnd_blt (hwnd DISCARD). Each frame: clear the back\n"
          "          buffer + copy a cleared 128x128 block into its top-left (no shaders) + Present(1,0) (default 30\n"
          "          frames). After DwmFlush the client area is BitBlt'd from the SCREEN dc and all 256x256 pixels must\n"
          "          match the last frame (+-4; a box around the mouse pointer is skipped); then the window is held\n"
          "          <holdsec> (default 2 s). Needs the interactive desktop (session 1); sets per-monitor DPI awareness.\n"
          "          Runs INSTEAD of the default suite. Picture: each window shows one slow gradient (background green\n"
          "          to magenta, 128x128 block magenta to green-cyan); no flashing.\n"
          "          (v1.23, flash-safe) same pacing limits as -window: at most\n"
          "          1/29 of the color sweep per frame, every window stays >= 1 s even with holdsec 0 and is hidden\n"
          "          before the swapchain and DirectComposition objects are released.\n"
          "          (v1.24) each window is already dark gray (64,64,64) when it appears, until its first frame.\n"
          "  -presentcaps  (v1.20, S13-3) zero-copy capability probe on the selected adapter, three sections, one\n"
          "          line each; 1 and 2 are recorded only, 3's readback is the only judged failure:\n"
          "          comp_swapchain / buf0_shared: CreateSwapChainForComposition (B8G8R8A8_UNORM, 2 buffers,\n"
          "          FLIP_SEQUENTIAL -- this UMD builds the back buffers as shared resources, misc 0x20002), then\n"
          "          IDXGIResource::GetSharedHandle and IDXGIResource1::CreateSharedHandle on buffer 0, return codes\n"
          "          and whether the handle is non-null (design A': can Vulkan import the DXGI swapchain buffer);\n"
          "          presentation: CreatePresentationFactory resolved from dcomp.dll at run time (no import-table\n"
          "          entry), IsPresentationSupported() and IsPresentationSupportedWithIndependentFlip() printed;\n"
          "          the reason (gle / hr) when the DLL, the export or the call fails (design D);\n"
          "          (v1.22, S13-14) qai_dflip / qai_iflip: D3DKMTQueryAdapterInfo types 19 (DIRECTFLIP_SUPPORT) and\n"
          "          28 (INDEPENDENTFLIP_SUPPORT) on the adapter opened by LUID; hwcomp: IDXGIOutput6::\n"
          "          CheckHardwareCompositionSupport flags per output (recorded only);\n"
          "          copy1080p: 20 CopyResource calls between two 1920x1080 B8G8R8A8_UNORM DEFAULT textures, each\n"
          "          timed copy + EVENT-query wait, avg and max printed, then a staging readback compared pixel by\n"
          "          pixel. Items: presentcaps_ran (probe infrastructure, offer_ran semantics) and copy_readback.\n"
          "          Without a name-matching adapter it falls back to adapter[0] with a NOTE (PC use). Runs INSTEAD\n"
          "          of the default suite.\n"
          "  -d3d111 (v1.21, S14-6) D3D11.1 interface probe on the main device, baseline on the current driver\n"
          "          (the UMD DDI switch comes in later tasks). Four judged items: d3d111_ifaces (QueryInterface\n"
          "          ID3D11Device1 / ID3D11DeviceContext1 / IDXGIDevice2), d3d111_clearview (ClearView then staging\n"
          "          readback), d3d111_discard (DiscardResource; the after-discard content is recorded only, the\n"
          "          device must stay alive and a re-clear must read back correct), d3d111_vs_cb1 (64-slot\n"
          "          constant buffer bound to the VS with first=16 num=16 via VSSetConstantBuffers1 -- both\n"
          "          multiples of 16 constants (256 B granularity), or the runtime silently drops the call --\n"
          "          the VS must see slot 16, not slot 0; readback + VSGetConstantBuffers1). CheckFeatureSupport (threading, doubles,\n"
          "          10.x hardware options, 11.1 options, architecture info, min precision) is printed as-is, not\n"
          "          judged. Without a name-matching adapter it falls back to adapter[0] with a NOTE (PC use), like\n"
          "          -presentcaps. Runs INSTEAD of the default suite.\n"
          "  -dflip  (v1.26, S13-28 = S13-6 6.3 D4) flip-model hwnd swapchain covering the primary monitor, three\n"
          "          segments of about 2 s each: 1) app window only, 2) a 320x200 dark borderless popup in the middle,\n"
          "          3) popup removed. The window is borderless WS_POPUP, the swapchain is 3 buffers, B8G8R8A8_UNORM,\n"
          "          FLIP_DISCARD, windowed, size = monitor rectangle. Picture (flash-safe, P0): fixed dark gray\n"
          "          background 0.10,0.10,0.12 plus one 48x48 teal block 0.00,0.80,0.70 moving horizontally by time\n"
          "          (about 220 px/s); no whole-screen color changes. The window and the popup are already dark gray\n"
          "          when they appear. Prints window / swapchain size, buffers, format, QueryAdapterInfo types 19 and\n"
          "          28 (recorded only; n/a on WARP), frames per segment, (v1.50) one line per segment with the presentation\n"
          "          mode of each frame ('dflip segN mode composed= overlay= none= failure= other=', from\n"
          "          IDXGISwapChainMedia::GetFrameStatisticsMedia, recorded only), TEST dflip (swapchain and popup built, >=\n"
          "          1 frame in each segment, no Present failure). Sets per-monitor DPI awareness before creating\n"
          "          the window, so the window and swapchain use the primary monitor's physical pixels. Needs the\n"
          "          interactive desktop; PC: -dflip -warp. Runs INSTEAD of the default suite.\n"
          "  -hwfq  (v1.45) hardware flip queue probe: borderless window covering the primary monitor and a\n"
          "          flip-model swapchain (6 buffers, B8G8R8A8_UNORM, FLIP_DISCARD, windowed, maximum frame\n"
          "          latency 6), so dwm can promote the app swapchain to independent flip and the driver can\n"
          "          queue several flips. Three segments: 1) Present(1,0) for about 3 s, no Sleep; 2) Present(2,0)\n"
          "          for about 3 s; 3) six frames at Present(2,0) (v1.56; interval 1 targets are due at the next\n"
          "          frame start and are never queued), then the swapchain and the window are destroyed with\n"
          "          frames still queued (the cancellation path); the line 'hwfq seg 3 before release' prints\n"
          "          GetLastPresentCount, the last shown PresentCount and how many frames are not yet shown.\n"
          "          After every frame of segments 1 and 2 it samples\n"
          "          GetFrameStatistics and counts how many refreshes each present took from the PresentCount\n"
          "          and SyncRefreshCount deltas; GetLastPresentCount is printed at the end of each segment.\n"
          "          Every presented frame of all three segments also samples the presentation mode\n"
          "          (v1.55: IDXGISwapChainMedia::GetFrameStatisticsMedia), and one line 'hwfq mode composed=\n"
          "          overlay= none= failure= n/a=' is printed at the end (counts only, not judged).\n"
          "          Picture (flash-safe, P0): same as -dflip, fixed dark gray background 0.10,0.10,0.12 plus\n"
          "          one 48x48 teal block 0.00,0.80,0.70 moving horizontally by time (about 220 px/s); no\n"
          "          whole-screen color changes. TEST hwfq_seg1 / hwfq_seg2: at least 60 frames, no Present\n"
          "          failure, and at least 90%% of the frames with statistics advance exactly one refresh per\n"
          "          present interval; TEST hwfq_exit: the six tail frames presented and the probe exited\n"
          "          normally. Setup failure counts one TEST hwfq_setup FAIL. Queueing happens only when the\n"
          "          driver declares the hardware flip queue; on other drivers it runs as a plain flip probe.\n"
          "          Needs the interactive desktop; goes with -warp / -luid / -t. PC: -hwfq -warp. Runs\n"
          "          INSTEAD of the default suite.\n"
          "          -cancel (v1.57, only with -hwfq): after segment 3 (and at least 1 s after its window is\n"
          "          gone) one more segment through the Presentation API (dcomp.dll CreatePresentationFactory,\n"
          "          IPresentationManager on a DirectComposition surface in a borderless window covering the\n"
          "          primary monitor): about 1 s of as-soon-as-possible presents, then 6 presents with\n"
          "          SetTargetTime 400, 450 .. 650 ms ahead, CancelPresentsFrom(first of them) 150 ms later,\n"
          "          one more present and a 700 ms wait. v1.58: the 10 presentation buffers are\n"
          "          SHARED | SHARED_NTHANDLE | SHARED_DISPLAYABLE, because dwm only gives displayable buffers\n"
          "          independent flip and overlay planes; without it the surface is composed and the cancel\n"
          "          never reaches the driver. B8G8R8A8_UNORM must report D3D11_FORMAT_SUPPORT2_DISPLAYABLE,\n"
          "          otherwise the segment is skipped. Prints 'hwfq seg3 cancel presentation: supported,\n"
          "          independent flip, buffers MiscFlags, displayable format support' and 'hwfq seg3 cancel:\n"
          "          ...' (present ids, CancelPresentsFrom HRESULT, the last PresentStatus of the queued ids,\n"
          "          independent flip statistics). Picture: every buffer is the same dark gray with the same\n"
          "          teal 48x48 block in the middle (static, shown and canceled frames are identical).\n"
          "          TEST hwfq_seg3_cancel PASS: queue, cancel and the following present all done; a missing\n"
          "          interface, IsPresentationSupported() = 0, no displayable format support or a failing\n"
          "          step prints TEST hwfq_seg3_cancel SKIP reason=<step> hr=<HRESULT> (never FAIL).\n"
          "          Whether the driver got the cancel is read from its kernel log, not from this probe.\n"
          "  -vrr    (v1.49) tearing-allowed flip probe: the same borderless window, swapchain and picture as\n"
          "          -dflip, but the swapchain is created with DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING and every frame\n"
          "          is Present(0, DXGI_PRESENT_ALLOW_TEARING). Prints the system tearing support\n"
          "          (IDXGIFactory5 DXGI_FEATURE_PRESENT_ALLOW_TEARING), then four bands of 49, 52, 55 and 58 fps\n"
          "          (-seconds each, default 2 s; all four are inside the usual 48..60 Hz Adaptive-Sync range, a\n"
          "          rate below the monitor minimum would be truncated by the longest frame). Each band prints the\n"
          "          presents, the frames with frame statistics, the median PresentCount step and the median\n"
          "          SyncQPCTime interval. Picture (flash-safe, P0): fixed dark gray background 0.10,0.10,0.12 plus\n"
          "          one 48x48 teal block 0.00,0.80,0.70 moving horizontally by time (about 220 px/s); no\n"
          "          whole-screen color changes. TEST vrr_49 / vrr_52 / vrr_55 / vrr_58: Present never failed\n"
          "          (whether the panel follows every frame is judged on the board separately). Setup failure\n"
          "          counts one TEST vrr_setup FAIL. Needs the interactive desktop; goes with -warp / -luid / -t\n"
          "          and its own -seconds. Runs INSTEAD of the default suite.\n"
          "  -pdur   (v1.49) present duration probe: the same window, swapchain and picture as -dflip (no tearing\n"
          "          flag), then IDXGISwapChainMedia (DXGI 1.3): CheckPresentDurationSupport for 416667, 417083,\n"
          "          333333 and 200000 prints the HRESULT and both closest values; when the first smaller value is\n"
          "          not 0 it is set with SetPresentDuration, a 24 fps segment of -seconds (default 2 s) is\n"
          "          presented, the median SyncQPCTime interval is printed, and the duration is reset to 0. TEST\n"
          "          pdur_query: all four queries return S_OK. TEST pdur_present: the median interval is within 2%%\n"
          "          of the set duration; it is SKIP when the driver answers smaller 0 (the user-mode drivers\n"
          "          currently answer 0/0). Picture: same as -vrr, no whole-screen color changes. Needs the\n"
          "          interactive desktop; goes with -warp / -luid / -t and its own -seconds. Runs INSTEAD of the\n"
          "          default suite.\n"
          "  -oneframe (v1.30, S18-3) BitBlt-model window that presents ONE frame per picture, to see whether a\n"
          "          single Present reaches the screen (the D3D9 path showed the previous frame). Same window,\n"
          "          picture and screen sampling as d3d9probe -tri: 256x256 client, topmost at (64,64), dark gray\n"
          "          (64,64,64) when it appears; swapchain B8G8R8A8, 2 buffers, DISCARD. Three pictures, about 1.1 s\n"
          "          each (flash-safe, P0): a green, then blue, then yellow triangle with vertices at pixel centers\n"
          "          (72,180) (184,180) (128,76) on the dark gray background, one Clear + Draw + Present(1,0) each.\n"
          "          300 ms after each Present and three DwmFlush calls it reads the screen DC at the triangle\n"
          "          center (128,145) (want the picture's color) and the client corner (8,8) (want 64,64,64), tol 4.\n"
          "          Items: one_window, one_draw1..3, one_scr_in1..3, one_scr_bg1..3 (SKIP without d3dcompiler_47).\n"
          "          Needs the interactive desktop; goes with -warp / -luid / -t only. Runs INSTEAD of the default suite.\n"
          "  -mpo  (v1.31, S13-195) overlay-plane probe: borderless window (default 960x540) centered on a monitor,\n"
          "          flip-model swapchain (3 buffers, B8G8R8A8_UNORM, FLIP_DISCARD, windowed), plus overlay support\n"
          "          per DXGI output (IDXGIOutput2::SupportsOverlays, IDXGIOutput3::CheckOverlaySupport for\n"
          "          B8G8R8A8_UNORM; n/a when the interface is missing). Picture (flash-safe, P0): fixed dark gray\n"
          "          background 0.10,0.10,0.12 plus one 48x48 teal block 0.00,0.80,0.70; the block moves horizontally\n"
          "          at about 220 px/s in buffer pixels (440 on screen with -scaled) for -seconds (default 6)\n"
          "          and then stays centered for -hold seconds (default 0 = one frame); no whole-screen color\n"
          "          changes. Once per second it samples\n"
          "          IDXGISwapChainMedia::GetFrameStatisticsMedia CompositionMode and prints\n"
          "          'mpo mode composed= overlay= none= failure= n/a=' at the end (counts only, not judged).\n"
          "          TEST mpo: swapchain built, >= 1 frame in each segment, no Present failure. Sets per-monitor DPI\n"
          "          awareness before creating the window. Needs the interactive desktop; goes with -warp / -luid /\n"
          "          -t. Runs INSTEAD of the default suite. PC: -mpo -warp -seconds 2 -hold 1.\n"
          "  -mpoyuv  (v1.42, DSP-MPO-YUV.T8) YUV overlay probe: reports, per DXGI output,\n"
          "          IDXGIOutput3::CheckOverlaySupport and IDXGIOutput4::CheckOverlayColorSpaceSupport for the\n"
          "          swapchain format and color space; then creates a YUV composition swapchain\n"
          "          (IDXGIFactoryMedia::CreateSwapChainForCompositionSurfaceHandle on a DirectComposition surface\n"
          "          handle, FLIP_SEQUENTIAL, 2 buffers, DXGI_SWAP_CHAIN_FLAG_YUV_VIDEO, NV12 or YUY2), puts it on a\n"
          "          DirectComposition visual in a borderless window centered on the selected monitor, prints the\n"
          "          SetColorSpace1 result and samples IDXGISwapChainMedia::GetFrameStatisticsMedia CompositionMode\n"
          "          once per second (recorded only). Picture (flash-safe, P0): fixed dark gray background\n"
          "          0.10,0.10,0.12 (26,26,31 on screen) plus one 48x48 teal block 0.00,0.80,0.70 (0,204,179); the\n"
          "          block moves horizontally at about 220 px/s for -seconds and then stays centered for -hold;\n"
          "          no whole-screen color change. Frames: NV12 goes through the video processor (input RGB full\n"
          "          range, output color space -cs); YUY2 is packed on the CPU with the -cs matrix (bt601 limit /\n"
          "          bt601 full / bt709 limit only; other color spaces SKIP with the reason) and copied into the\n"
          "          buffer. Buffer width and height are rounded down to even numbers. TEST mpoyuv: swapchain\n"
          "          built, >= 1 frame in each segment, no Present failure; when the composition swapchain or a\n"
          "          video processor cannot be created (WARP, session 0, a driver without YUV composition support\n"
          "          or without a video processor) the item is SKIP with the HRESULT and the failing call. With\n"
          "          -scaled the swapchain is half the window (rounded down to even numbers) and the composition\n"
          "          visual scales the picture 2x, so the 48x48 block stays 48x48 in the buffer and shows about\n"
          "          96x96 on screen. Sets per-monitor DPI awareness before creating the window. Needs the\n"
          "          interactive desktop; goes with -warp / -luid / -t and its own -display / -size / -seconds /\n"
          "          -hold / -scaled / -fmt / -cs. Runs INSTEAD of the default suite. PC: -mpoyuv -warp -seconds 2\n"
          "          -hold 1.\n"
          "  -dswap   (v1.46) decode swap chain probe: builds the conditions a browser uses for\n"
          "          hardware-decoded video -- NV12, D3D11_BIND_DECODER, not shared, ArraySize = -slices (2..8,\n"
          "          default 4) -- creates a borderless 960x540 window centered on the selected monitor, and calls\n"
          "          IDXGIFactoryMedia::CreateDecodeSwapChainForCompositionSurfaceHandle (flags\n"
          "          DXGI_SWAP_CHAIN_FLAG_FULLSCREEN_VIDEO, pRestrictToOutput NULL) on a DirectComposition surface\n"
          "          handle put on a visual in that window. Each slice is drawn first as a BGRA picture (fixed dark\n"
          "          gray background 0.10,0.10,0.12 plus one 48x48 teal block 0.00,0.80,0.70), converted to a\n"
          "          single-layer NV12 texture by the video processor (output color space -cs) and copied into\n"
          "          array slice k; after each copy it prints one 'dswap slice <k> marker x= y= size= hr=' line\n"
          "          with the block position in screen coordinates (capture-check.ps1 compares these). The source rect is\n"
          "          the whole texture; the destination size and the target rect are the whole window, so with -scaled\n"
          "          the 480x270 texture is stretched to 960x540. SetSourceRect / SetDestSize / SetTargetRect /\n"
          "          SetColorSpace each print their HRESULT and, when a call fails, what the picture looks like\n"
          "          afterwards (a failed geometry call leaves the picture 1:1, markers are then not on-screen coordinates).\n"
          "          -cs 6/7/8 maps to DXGI_MULTIPLANE_OVERLAY_YCbCr_FLAGS (6 = NOMINAL_RANGE, 7 = 0, 8 =\n"
          "          NOMINAL_RANGE|BT709; default 8). Every 500 ms it calls PresentBuffer(k, 1, 0) for the next\n"
          "          slice until -seconds have passed (v1.53: the first 25 presents print one 'dswap present n='\n"
          "          line each, later ones only when they fail, then one 'dswap present total= failed=' line; every\n"
          "          line is flushed at once, so a script reading the redirected output sees 'dswap present n=1'\n"
          "          while the window is shown) and once per second samples the presentation mode\n"
          "          ('dswap mode composed= overlay= none=\n"
          "          failure= other='; counts only, not judged -- a decode swap chain has no IDXGISwapChainMedia, so\n"
          "          the counter is 'other' unless the runtime answers). Picture (flash-safe, P0): fixed background,\n"
          "          only the 48x48 block changes position, at most every 500 ms; no whole-screen color change.\n"
          "          Block k sits at x = 64 + k x spacing, with 192 for up to 5 slices (96 with -scaled); from 6\n"
          "          slices on the spacing narrows so every block stays inside the texture, and the 'dswap picture'\n"
          "          line prints the value in use. With -scaled the texture is half the window (480x270), the block\n"
          "          is 24x24 in it and the swap chain stretches it to 960x540, so it is still 48x48 on screen.\n"
          "          TEST dswap: texture and swap chain built, every PresentBuffer returns S_OK, at least 2 x slices\n"
          "          presents; with -scaled the four calls above must also succeed. When the decoder texture cannot\n"
          "          be created (WARP has no decoder), IDXGIFactoryMedia is unavailable or the swap chain cannot be\n"
          "          created, the item is SKIP with the HRESULT and the failing call. Sets per-monitor DPI awareness\n"
          "          before creating the window. Needs the interactive desktop; goes with -warp / -luid / -t and its\n"
          "          own -display / -seconds / -slices / -cs / -scaled. Runs INSTEAD of the default suite. PC:\n"
          "          -dswap -warp -seconds 2.\n"
          "  -hdr10  (v1.36, DSP.T5) HDR10 output probe: a borderless window that covers the selected monitor\n"
          "          (default the primary monitor) and a flip-model swapchain (3 buffers, R10G10B10A2_UNORM,\n"
          "          FLIP_DISCARD, windowed). Prints one line each for IDXGISwapChain3::CheckColorSpaceSupport,\n"
          "          SetColorSpace1(RGB_FULL_G2084_NONE_P2020) and IDXGISwapChain4::SetHDRMetaData (HDR10, max\n"
          "          mastering luminance 600 cd/m2, MaxCLL 600, MaxFALL 400, BT.2020 primaries); n/a when the\n"
          "          interface is unavailable, which is not a failure. Picture (flash-safe, P0): static dark gray\n"
          "          background (about 10 cd/m2) with one row of four 200x200 gray blocks, ST2084 (PQ) encoded to\n"
          "          about 100, 200, 400 and 600 cd/m2 (brighter than the normal desktop); the same picture every\n"
          "          frame, no movement and no color changes. TEST hdr10: swapchain built, at least one frame\n"
          "          presented, no Present failure. Needs the interactive desktop; goes with -warp / -luid / -t, not\n"
          "          with -selftest-crash. Runs INSTEAD of the default suite. PC: -hdr10 -warp -hold 1.\n"
          "  -display N  (v1.31, with -mpo, -mpoyuv, -dswap or -hdr10) monitor index 1..16 (as printed by the 'mpo\n"
          "          monitor[n]' / 'mpoyuv monitor[n]' / 'dswap monitor[n]' / 'hdr10 monitor[n]' lines; 0 or above 16\n"
          "          is a usage error, exit 64); default the primary monitor. -mpo, -mpoyuv and -dswap center their\n"
          "          window on that monitor and do not cover it; -hdr10 covers it.\n"
          "  -size WxH  (v1.31, with -mpo, -mpoyuv or -wsicaps) window client area and picture area, 16..8192 each\n"
          "          (default 960x540 for -mpo / -mpoyuv and 480x270 for -wsicaps); clamped to the selected monitor,\n"
          "          and for -mpoyuv rounded down to even numbers.\n"
          "  -seconds S  (v1.31, with -mpo or -mpoyuv; v1.46 with -dswap) moving segment (default 6) or -dswap\n"
          "          presentation time, 1..3600 s (default 8 for -dswap). With -dflip (v1.52): length of the first\n"
          "          segment (default 2); the other two segments keep 2 s.\n"
          "  -hold H  (v1.31, with -mpo, -mpoyuv or -hdr10; v1.54 also with -fsfront) -mpo / -mpoyuv still segment,\n"
          "          0..3600 s (default 0; the block still gets one frame at the center); -hdr10 static picture\n"
          "          duration, 0..3600 s (default 20); -fsfront: after the first Present it stays in exclusive\n"
          "          fullscreen for H s and presents the same clear color every 100 ms (step 'fsfront: hold in\n"
          "          fullscreen', default 0 = no hold).\n"
          "  -scaled  (v1.31, with -mpo; v1.44 also with -mpoyuv; v1.46 also with -dswap) the picture buffer is half\n"
          "          the window size, so DWM must stretch it: -mpo uses DXGI_SCALING_STRETCH, -mpoyuv rounds the half\n"
          "          size down to even numbers and sets a 2x scale transform on the composition visual, -dswap sets\n"
          "          the decode swap chain's destination size and target rect to the full window. Without it the\n"
          "          buffer equals the window.\n"
          "  -fmt nv12|yuy2  (v1.42, with -mpoyuv) swapchain format (default nv12); the buffer width and height are\n"
          "          rounded down to even numbers.\n"
          "  -cs N  (v1.42, with -mpoyuv; v1.46 with -dswap) -mpoyuv: DXGI color space 0..24 of the swapchain\n"
          "          (IDXGISwapChain3::SetColorSpace1) and of the video processor output (default 8 =\n"
          "          YCBCR_STUDIO_G22_LEFT_P709); the answers are recorded, not judged. YUY2 is packed on the CPU only\n"
          "          for 6, 7 and 8; other values SKIP. -dswap: 6, 7 or 8 only, the SetColorSpace YCbCr flags and the\n"
          "          video processor output color space.\n"
          "  -longwin S  (v1.32, INS-HU-PROC.T1) long-duration window: a 256x256 topmost window at (64,64), dark\n"
          "          gray (64,64,64) when it appears, BitBlt-model swapchain (B8G8R8A8, 2 buffers, DISCARD), static\n"
          "          picture for S seconds (1..86400, wall clock): fixed dark gray background 0.10,0.10,0.12 plus a\n"
          "          fixed teal triangle 0.00,0.80,0.70 drawn into the top-left quarter viewport. Same picture every\n"
          "          frame, Present(1,0) about every 16 ms; no gradient, no per-frame color change (flash-safe, P0).\n"
          "          When Present or the constant-buffer Map returns DXGI_ERROR_DEVICE_REMOVED /\n"
          "          DXGI_ERROR_DEVICE_RESET (or GetDeviceRemovedReason reports one), it prints the call, HRESULT\n"
          "          and reason, releases the swapchain, back buffer, RTV, draw kit, context and device, then\n"
          "          rebuilds the device and swapchain on the same adapter and feature level and keeps drawing.\n"
          "          A rebuild failure prints the step and HRESULT and stops as FAIL. When the time is up it waits at\n"
          "          most 15 s more for a frame and then stops as FAIL. The window stays >= 1 s and is\n"
          "          hidden before its objects are released. Items: longwin (all rebuilds succeeded and the last\n"
          "          frame succeeded; 0 removals = pass, no frame presented = FAIL). Goes with -warp / -luid /\n"
          "          -winsize / -t and the generic -fl10 only. Needs the interactive desktop; PC: -longwin 5 -warp.\n"
          "  -fsfront  (v1.39) fullscreen primary readback: a borderless window over the primary monitor with a\n"
          "          BitBlt-model swapchain (1 buffer, DISCARD, B8G8R8A8_UNORM); SetFullscreenState(TRUE) makes the\n"
          "          runtime create the primary surface through this UMD (its allocation carries F_SCANOUT or the\n"
          "          shared displayable flags 0x21). The back buffer is cleared to one still dark gray\n"
          "          (0.10,0.10,0.12 = 26,26,31). The readback tries six front-buffer variants, each printing one\n"
          "          line with its hr: IDXGIOutput::GetDisplaySurfaceData and IDXGIOutput1::GetDisplaySurfaceData1,\n"
          "          destination STAGING with CPU read+write and destination DEFAULT copied to STAGING, format\n"
          "          B8G8R8A8_UNORM and the output's current mode format (from GetDisplayModeList), and one variant\n"
          "          reading through the swapchain's containing output. A seventh variant creates a FLIP_DISCARD\n"
          "          swapchain and tries fullscreen. Each successful variant is compared with the clear color at the\n"
          "          center and the four corners (tolerance 4). Before Present it also copies the swapchain's\n"
          "          displayable buffer (0x21, not CPU mappable) into a STAGING texture and compares the same five\n"
          "          points; when no front-buffer variant reaches the driver that copy is the judged readback path.\n"
          "          Before the readback it prints the fullscreen state, the chosen and containing outputs (with\n"
          "          their pointers), both adapter LUIDs and the current mode; a failure repeats them in the FAIL\n"
          "          reason. Then it leaves fullscreen. One frame only, no color change, no flashing (P0, see\n"
          "          docs/testing/display-safety.md). TEST fs_front: fullscreen entered, one Present, one readback\n"
          "          path reached the driver and all five points match; the TEST line names that path. Needs the\n"
          "          interactive desktop; goes with -warp / -luid / -t. Runs INSTEAD of the default suite. By\n"
          "          default the adapter is picked automatically; use -luid <hi>:<lo> to select one. On the PC this\n"
          "          needs a real local GPU and a non-remote session: -warp selects WARP, which cannot enter\n"
          "          exclusive fullscreen, so SetFullscreenState returns 0x887A0022 (see docs/d3d-umd/resources/\n"
          "          resources-upload/testing.md). PC: -fsfront, or -fsfront -luid <hi>:<lo>.\n"
          "  -wsicaps  (v1.43, VK-WSI.T1) evidence probe for HDR / 10-bit swapchains, present statistics and\n"
          "          exclusive fullscreen. Five segments, each printing the HRESULTs it gets; failures inside a\n"
          "          segment are recorded and never stop the later ones:\n"
          "          A (no window): 256x256 SHARED|SHARED_NTHANDLE, RENDER_TARGET|SHADER_RESOURCE textures in\n"
          "          B8G8R8A8_UNORM, R10G10B10A2_UNORM and R16G16B16A16_FLOAT plus CreateSharedHandle, then one\n"
          "          line per output with IDXGIOutput6::GetDesc1 (name, rect, BitsPerColor, ColorSpace, MaxLuminance).\n"
          "          B (one composition swapchain per format, FLIP_SEQUENTIAL, 2 buffers, ALPHA IGNORE, bound to a\n"
          "          DirectComposition visual on the window): CheckColorSpaceSupport, SetColorSpace1 and\n"
          "          SetHDRMetaData (BT.2020 primaries, max mastering 600 cd/m2, MaxCLL 600, MaxFALL 400) for color\n"
          "          spaces 0, 1 and 12; 90 frames with GetLastPresentCount and GetFrameStatistics every frame\n"
          "          (hr changes, first successful frame, DISJOINT count, other failures, min/max difference of the\n"
          "          two counts, SyncRefreshCount advance); then statistics once 100 ms after the last Present and\n"
          "          once after DwmFlush; then 30 frames while minimized and 30 while fully covered by a second\n"
          "          same-color window, each printing the Present1 hr and whether the counts advanced.\n"
          "          C: SetFullscreenState(TRUE, primary output) on B's 8-bit composition swapchain, plus\n"
          "          GetFullscreenState and GetContainingOutput (a composition swapchain is expected to be refused).\n"
          "          D: window swapchains FLIP_DISCARD and FLIP_SEQUENTIAL on a borderless window covering the\n"
          "          primary monitor: foreground/focus, CreateSwapChainForHwnd without flags, MakeWindowAssociation\n"
          "          (NO_WINDOW_CHANGES|NO_ALT_ENTER) on the factory from GetParent, 30 frames, SetFullscreenState\n"
          "          (TRUE) with its time, GetFullscreenState, one Present1 without ResizeBuffers, ResizeBuffers, 90\n"
          "          frames, at least 3 s in fullscreen with the stop statistics, SetFullscreenState(FALSE),\n"
          "          ResizeBuffers, 30 frames; the two passes are at least 3 s apart.\n"
          "          E: on the small window, a composition chain (30,30,36) bound first and presented, then a window\n"
          "          chain (26,26,31) created and presented under the visual, the visual cleared with\n"
          "          SetContent(NULL)+Commit (the picture becomes the window chain), the window chain released and a\n"
          "          new one created immediately (first rebuild), then another after ClearState+Flush (second\n"
          "          rebuild), and finally the composition chain rebound and presented. Each switch stays >= 2 s so\n"
          "          screenshots can tell 26,26,31 (window chain) from 30,30,36 (composition chain).\n"
          "          Picture (P0, see docs/testing/display-safety.md): one still dark gray client area, no color\n"
          "          changes and no flashing; the exclusive fullscreen window uses the same dark gray. Needs the\n"
          "          interactive desktop; goes with -warp / -luid / -t and its own -size. Runs INSTEAD of the\n"
          "          default suite. TEST wsicaps: PASS only if all five segments ran to their end; it judges the\n"
          "          probe's own infrastructure, not the answers. Board: -wsicaps -t 180000 (do NOT run on the PC:\n"
          "          it opens windows and WARP is unrelated to the board).\n"
          "  -rotate (v1.41) no-window flip-resource-identity criteria on a second device created\n"
          "          with BGRA_SUPPORT|VIDEO_SUPPORT. rot_rtv / rot_uav / rot_vp_out each own an independent 64x64\n"
          "          BGRA, two-buffer, FLIP_SEQUENTIAL CreateSwapChainForComposition swapchain with no visual. Buffer 0\n"
          "          and each view are obtained once and reused for frames k=1..6; before every Present(0,0), the center\n"
          "          four pixels (31,31),(32,31),(31,32),(32,32) are copied to staging and read. RTV and UAV use exact\n"
          "          per-byte clear-color comparisons (UAV: DXGI_USAGE_UNORDERED_ACCESS + ClearUnorderedAccessViewFloat).\n"
          "          VP updates a 64x64 DEFAULT, BindFlags=0 NV12 input (Y=16+32*k, U/V=128, pitch=64, UV after Y),\n"
          "          then Blts through the same input view to both the reused swapchain output view and a normal BGRA\n"
          "          RENDER_TARGET reference output view in each frame; their 16 center bytes must be identical. Input and\n"
          "          output color spaces, SourceRect/DestRect/OutputTargetRect and a zeroed single enabled stream are set\n"
          "          explicitly. A CreateSwapChainForComposition failure in session 0 is SKIP with its HRESULT; UAV\n"
          "          creation failure for unsupported usage is also SKIP (view creation and all other failures are FAIL).\n"
          "          Runs INSTEAD of the default suite; only -warp / -luid / -t combine with it.\n"
          "  -stereo (v1.47, DSP-TOP.T17) stereo availability probe, query-only unless -fullscreen is given.\n"
          "          One line per subtest, 'D11P-STEREO <name> ...': windowed_enabled prints\n"
          "          IDXGIFactory2::IsWindowedStereoEnabled; modes prints, per DXGI output of the selected\n"
          "          adapter, the count of GetDisplayModeList1(B8G8R8A8_UNORM, DXGI_ENUM_MODES_STEREO), how\n"
          "          many of them carry Stereo=TRUE, and the first 8 entries as WxH@num/den (+s = stereo)\n"
          "          (the modes item is SKIP when the adapter has no outputs, as on WARP); per output two\n"
          "          record-only lines follow: modes_disabled repeats the call with STEREO|DISABLED_STEREO\n"
          "          (DXGI lists stereo modes with STEREO alone only while the system stereo setting is on),\n"
          "          kmt prints the VidPN source, D3DKMTGetDisplayModeList count and Flags.Stereo count\n"
          "          (D3DKMTOpenAdapterFromGdiDisplayName) and the output color space from GetDesc1;\n"
          "          array_share creates a 64x64 two-array-slice B8G8R8A8 texture (MISC_SHARED |\n"
          "          MISC_SHARED_NTHANDLE, RT|SRV) and hands its NT handle to a child process (same-LUID\n"
          "          adapter, own device) which opens it with OpenSharedResource1 -- the create and open\n"
          "          HRESULTs are recorded only (the WDDM 1.2 cross-process texture-array sharing check).\n"
          "          With -fullscreen, on the first output that has stereo modes a borderless window covering\n"
          "          that output is created and CreateSwapChainForHwnd builds a directly-fullscreen stereo\n"
          "          swapchain (desc1.Stereo=TRUE, size and refresh of the stereo mode that prefers the\n"
          "          desktop resolution); the two-array back buffer is cleared per frame, left slice dark\n"
          "          gray (0.15,0.15,0.15), right slice dark teal (0.10,0.25,0.25), 120 frames, no color\n"
          "          change (flash-safe, P0), then fullscreen is exited. The create / present HRESULTs are\n"
          "          recorded only; a create failure is the system's answer and the subtest is SKIP\n"
          "          reason=create_failed. SKIP reason=no_stereo_modes when no output enumerates a stereo-capable\n"
          "          mode. PASS/FAIL only judge the probe's own infrastructure (factory, window, views, child process), like\n"
          "          -wsicaps. The query part needs no visible window; -fullscreen needs the interactive\n"
          "          desktop. Runs INSTEAD of the default suite; only -warp / -luid / -t combine with it.\n"
          "  -fullscreen  (v1.47, with -stereo) also run the fullscreen stereo swapchain subtest.\n"
          "  -agedevict offscreen imported-allocation aging probe; no windows. Parent shares a 1536x1536\n"
          "          BGRA quadrant texture; child device A imports it, other devices fill the process's\n"
          "          LOCAL video-memory usage (64 MiB blocks, at most 2 GiB per device). A submits unrelated\n"
          "          64x64 clears every 250 ms for expected grace + 10 s (max 70 s), then rereads the texture.\n"
          "          TEST aged_import checks open/reference/content; aged_pressure is SKIP below 0.750.\n"
          "          Driver summary and ETW determine actual eviction. Only -warp / -luid / -t combine.\n"
          "  -agedtarget N with -agedevict: target pressure in thousandths, 750..950 (default 850).\n"
          "  -agedmib N with -agedevict: total fill cap in MiB, 64..8192 (default 6144), rounded down to\n"
          "          whole 64 MiB blocks. PC self-test: -warp -agedevict -agedmib 256.\n"
          "  -selftest-crash  (v1.29) deliberately write through a null pointer to test crash diagnostics;\n"
          "          prints the exception address with module+offset and writes a minidump. Runs INSTEAD of\n"
          "          every test suite; -warp is accepted for the PC self-test command.\n"
          "  -t      watchdog timeout in ms (default %u; raised automatically if too tight for -hang / -share / -window /\n"
          "          -dflip / -hwfq / -vrr / -pdur / -mpo / -mpoyuv / -dswap / -hdr10 / -longwin / -fsfront)\n"
          "exit: 0 pass, 1 judged FAIL, 2 no adapter selected, 3 DXGI factory, 4 TIMEOUT, 10 abort(), 64 usage,\n"
          "      0xC0000005 etc = crash (CRASH block)\n",
          PROBE_VERSION, g_hang_to_ms, g_win_frames, g_timeout_ms);
}

/* -umd：进程内握手 d3d10umd DLL（PC 冒烟；不改注册表） ------------------------------------------ */
static void
probe_umd(const char *dll)
{
   typedef HRESULT(APIENTRY * PFN_OPENADAPTER10_2)(D3D10DDIARG_OPENADAPTER *);

   step_begin("umd LoadLibrary");
   HMODULE mod = LoadLibraryA(dll);
   if (mod) {
      step_ok();
   } else {
      step_fail("LoadLibraryA failed (GetLastError follows)");
      printf("ERROR: GetLastError() = %lu\n", (unsigned long)GetLastError());
   }
   count(mod != NULL, "umd_load");
   if (!mod) {
      return;
   }

   step_begin("umd OpenAdapter10_2");
   PFN_OPENADAPTER10_2 open10_2 = (PFN_OPENADAPTER10_2)(void *)(uintptr_t)GetProcAddress(mod, "OpenAdapter10_2");
   if (!open10_2) {
      step_fail("no OpenAdapter10_2 export");
      count(0, "umd_open");
      return;
   }

   D3D10_2DDI_ADAPTERFUNCS funcs2;
   D3DDDI_ADAPTERCALLBACKS acb;
   D3D10DDIARG_OPENADAPTER oa;
   memset(&funcs2, 0, sizeof(funcs2));
   memset(&acb, 0, sizeof(acb));
   memset(&oa, 0, sizeof(oa));
   oa.hRTAdapter.handle = NULL;
   oa.Interface = D3D10_0_DDI_INTERFACE_VERSION;
   oa.Version = D3D10_0_DDI_BUILD_VERSION;
   oa.pAdapterCallbacks = &acb;
   oa.pAdapterFuncs_2 = &funcs2;

   printf("\n    calling OpenAdapter10_2 with Interface=0x%08x Version=0x%08x\n", oa.Interface, oa.Version);
   HRESULT hr = open10_2(&oa);
   printf("    OpenAdapter10_2 -> 0x%08lx\n", (unsigned long)hr);
   int opened = SUCCEEDED(hr) && funcs2.pfnCloseAdapter != NULL && funcs2.pfnCreateDevice != NULL &&
                funcs2.pfnCalcPrivateDeviceSize != NULL;
   if (opened) {
      step_ok();
   } else {
      step_fail("OpenAdapter10_2 failed or left the adapter table empty");
   }
   count(opened, "umd_open");
   if (!opened) {
      return;
   }

   step_begin("umd GetSupportedVersions");
   UINT32 entries = 0;
   hr = funcs2.pfnGetSupportedVersions(oa.hAdapter, &entries, NULL);
   printf("\n    GetSupportedVersions(size query) -> 0x%08lx entries=%u\n", (unsigned long)hr, entries);
   int vers_ok = SUCCEEDED(hr) && entries > 0 && entries <= 64;
   if (vers_ok) {
      UINT64 vers[64];
      vers[0] = 0;
      hr = funcs2.pfnGetSupportedVersions(oa.hAdapter, &entries, vers);
      printf("    GetSupportedVersions(read) -> 0x%08lx\n", (unsigned long)hr);
      vers_ok = SUCCEEDED(hr);
      if (vers_ok) {
         for (UINT32 i = 0; i < entries; ++i) {
            printf("    supported DDI version[%u] = 0x%016llx\n", i, (unsigned long long)vers[i]);
         }
      }
   }
   if (vers_ok) {
      step_ok();
   } else {
      step_fail("GetSupportedVersions failed");
   }
   count(vers_ok, "umd_versions");

   /* -x3 时伪造一次 CreateDevice（全 0 的 KT/UM 回调表与 DXGI 表，Runtime 句柄全 NULL）。
    * 目的：电脑上没有本项目的 GPU 内核驱动，也没有注册 D3D 用户态驱动，运行时的真 CreateDevice
    * 永远走不到本项目的 DLL；伪造一次让驱动的冒烟在电脑上能被触发——预期它在回调检查步就停、
    * CreateDevice 正常返回（判据仅看"调用了且正常返回"，冒烟的步进明细仅在驱动日志里）。 */
   if (g_x3 && funcs2.pfnCalcPrivateDeviceSize && funcs2.pfnCreateDevice && funcs2.pfnCloseAdapter) {
      step_begin("umd CreateDevice (x3)");
      D3D10DDIARG_CALCPRIVATEDEVICESIZE cpds;
      memset(&cpds, 0, sizeof(cpds));
      SIZE_T privsz = funcs2.pfnCalcPrivateDeviceSize(oa.hAdapter, &cpds);
      void *priv = calloc(1, privsz ? privsz : 1);
      printf("\n    CalcPrivateDeviceSize -> %llu bytes\n", (unsigned long long)privsz);
      D3D10DDI_DEVICEFUNCS dfuncs;
      D3DDDI_DEVICECALLBACKS kt;
      D3D10DDI_CORELAYER_DEVICECALLBACKS um;
      DXGI_DDI_BASE_FUNCTIONS dxgif;
      DXGI_DDI_BASE_CALLBACKS dxgicb;
      D3D10DDIARG_CREATEDEVICE cd;
      memset(&dfuncs, 0, sizeof(dfuncs));
      memset(&kt, 0, sizeof(kt));
      memset(&um, 0, sizeof(um));
      memset(&dxgif, 0, sizeof(dxgif));
      memset(&dxgicb, 0, sizeof(dxgicb));
      memset(&cd, 0, sizeof(cd));
      cd.hRTDevice.handle = NULL;
      cd.Interface = D3D10_0_DDI_INTERFACE_VERSION;
      cd.Version = D3D10_0_DDI_BUILD_VERSION;
      cd.pKTCallbacks = &kt;
      cd.pDeviceFuncs = &dfuncs;
      cd.hDrvDevice.pDrvPrivate = priv;
      cd.DXGIBaseDDI.pDXGIDDIBaseFunctions = &dxgif;
      cd.DXGIBaseDDI.pDXGIBaseCallbacks = &dxgicb;
      cd.hRTCoreLayer.handle = NULL;
      cd.pUMCallbacks = &um;
      hr = funcs2.pfnCreateDevice(oa.hAdapter, &cd);
      printf("    CreateDevice(zeroed callbacks, RK_X3=1) -> 0x%08lx (X3 detail in the UMD log)\n",
             (unsigned long)hr);
      int x3_ok = SUCCEEDED(hr) && priv != NULL;
      if (x3_ok) {
         D3D10DDI_HDEVICE hd;
         hd.pDrvPrivate = priv;
         dfuncs.pfnDestroyDevice(hd);
      }
      free(priv);
      if (x3_ok) {
         step_ok();
      } else {
         step_fail("CreateDevice with zeroed callbacks failed or CalcPrivateDeviceSize gave 0");
      }
      count(x3_ok, "x3_createdevice");
   }

   step_begin("umd CloseAdapter");
   hr = funcs2.pfnCloseAdapter(oa.hAdapter);
   if (SUCCEEDED(hr)) {
      step_ok();
   } else {
      step_fail("CloseAdapter failed (leaked adapter object)");
   }
   FreeLibrary(mod);
}

/* ---- 主流程 --------------------------------------------------------------------------------------------------------- */
int
main(int argc, char **argv)
{
   const char *umd_path = NULL;
   LUID want_luid;
   int have_luid = 0;
   const D3D_FEATURE_LEVEL fls[] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                     D3D_FEATURE_LEVEL_10_0 };
   const char *got_fl = "none";
   int exit_code = EXIT_PASS;

   SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
   SetUnhandledExceptionFilter(crash_filter);
   signal(SIGABRT, on_abort);
   QueryPerformanceFrequency(&g_qpf);
   QueryPerformanceCounter(&g_qpc0);

   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (strcmp(a, "-luid") == 0 && i + 1 < argc) {
         unsigned long long hi = 0, lo = 0;
         if (sscanf(argv[++i], "%llx:%llx", &hi, &lo) == 2) {
            want_luid.HighPart = (LONG)hi;
            want_luid.LowPart = (DWORD)lo;
            have_luid = 1;
         } else {
            usage();
            return EXIT_USAGE;
         }
      } else if (strcmp(a, "-umd") == 0 && i + 1 < argc) {
         umd_path = argv[++i];
      } else if (strcmp(a, "-x3") == 0) {
         g_x3 = 1;
      } else if (strcmp(a, "-hang") == 0) {
         g_hang = 1;
         if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') { /* 可选值：-hang [ms] */
            g_hang_to_ms = (uint32_t)strtoul(argv[++i], NULL, 10);
            if (g_hang_to_ms == 0) {
               usage();
               return EXIT_USAGE;
            }
         }
      } else if (strcmp(a, "-t") == 0 && i + 1 < argc) {
         g_timeout_ms = (uint32_t)strtoul(argv[++i], NULL, 10);
         if (g_timeout_ms == 0) {
            usage();
            return EXIT_USAGE;
         }
      } else if (strcmp(a, "-share") == 0) {
         g_share = 1;
      } else if (strcmp(a, "-agedevict") == 0) {
         g_agedevict = 1;
      } else if (strcmp(a, "-agedtarget") == 0 || strcmp(a, "-agedmib") == 0) {
         const int target = strcmp(a, "-agedtarget") == 0;
         if (i + 1 >= argc || !aged_uint(a, argv[++i], target ? 750 : 64, target ? 950 : 8192,
                                          target ? &g_aged_target : &g_aged_mib)) {
            usage();
            return EXIT_USAGE;
         }
         g_aged_args = 1;
      } else if (strcmp(a, "-agedchild") == 0 && i + 4 < argc) {
         char *end = NULL, tail;
         unsigned long long hi = 0, lo = 0;
         const char *value = argv[++i];
         g_aged_handle = strtoull(value, &end, 16);
         if (end == value || *end || !g_aged_handle ||
             sscanf(argv[++i], "%llx:%llx%c", &hi, &lo, &tail) != 2 || hi > UINT32_MAX || lo > UINT32_MAX ||
             !aged_uint("agedchild target", argv[++i], 750, 950, &g_aged_target) ||
             !aged_uint("agedchild cap_mib", argv[++i], 64, 8192, &g_aged_mib)) {
            usage();
            return EXIT_USAGE;
         }
         g_aged_luid.HighPart = (LONG)hi;
         g_aged_luid.LowPart = (DWORD)lo;
         g_agedchild = 1;
      } else if (strcmp(a, "-share-loops") == 0 && i + 1 < argc) { /* -share 的子进程反复打开 / 关闭 N 次 */
         g_share_loops = (unsigned)strtoul(argv[++i], NULL, 10);
         if (g_share_loops == 0 || g_share_loops > 1000000u) {
            usage();
            return EXIT_USAGE;
         }
      } else if (strcmp(a, "-sharex") == 0) { /* 扩展资源共享的组合判据 */
         g_sharex = 1;
      } else if (strcmp(a, "-displayable") == 0) { /* 可显示分配的判据 */
         g_displayable = 1;
      } else if (strcmp(a, "-rotate") == 0) { /* 交换链缓冲身份轮换 */
         g_rotate = 1;
      } else if (strcmp(a, "-sharexfl") == 0 && i + 1 < argc) { /* -sharex 的设备功能等级 */
         const char *v = argv[++i];
         if (strcmp(v, "10_0") == 0) {
            g_sharexfl = (int)D3D_FEATURE_LEVEL_10_0;
         } else if (strcmp(v, "10_1") == 0) {
            g_sharexfl = (int)D3D_FEATURE_LEVEL_10_1;
         } else if (strcmp(v, "11_0") == 0) {
            g_sharexfl = (int)D3D_FEATURE_LEVEL_11_0;
         } else if (strcmp(v, "11_1") == 0) {
            g_sharexfl = (int)D3D_FEATURE_LEVEL_11_1;
         } else {
            usage();
            return EXIT_USAGE;
         }
      } else if (strcmp(a, "-sharexchild") == 0 && i + 4 < argc) { /* 内部参数：-sharex 父进程起的子进程 */
         unsigned long long chi = 0, clo = 0;
         g_sharexchild_name = argv[++i];
         g_sharexchild_nt = strcmp(argv[++i], "nt") == 0;
         g_sharexchild_handle = strtoull(argv[++i], NULL, 16);
         if (sscanf(argv[++i], "%llx:%llx", &chi, &clo) != 2) {
            usage();
            return EXIT_USAGE;
         }
         g_sharexchild_luid.HighPart = (LONG)chi;
         g_sharexchild_luid.LowPart = (DWORD)clo;
         while (g_sharexchild_hashes < 6 && i + 1 < argc && argv[i + 1][0] != '-') { /* genmips 的各级哈希 */
            g_sharexchild_hash[g_sharexchild_hashes++] = strtoull(argv[++i], NULL, 16);
         }
      } else if (strcmp(a, "-window") == 0) { /* 窗口交换链出图；可选 frames / holdsec */
         g_window = 1;
         if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') {
            g_win_frames = (uint32_t)strtoul(argv[++i], NULL, 10);
            if (g_win_frames == 0 || g_win_frames > 100000u) {
               usage();
               return EXIT_USAGE;
            }
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') {
               uint32_t hold_s = (uint32_t)strtoul(argv[++i], NULL, 10);
               if (hold_s == 0 || hold_s > 3600u) {
                  usage();
                  return EXIT_USAGE;
               }
               g_win_hold_ms = hold_s * 1000u;
            }
         }
      } else if (strcmp(a, "-winsize") == 0 && i + 1 < argc) { /* -window 的客户区与交换链尺寸 */
         unsigned w = 0, h = 0;
         char tail = 0;
         if (sscanf(argv[++i], "%ux%u%c", &w, &h, &tail) != 2 || w < 16u || h < 16u || w > 8192u || h > 8192u) {
            printf("ERROR: -winsize takes <width>x<height>, each 16..8192 (got \"%s\")\n", argv[i]);
            usage();
            return EXIT_USAGE;
         }
         g_win_w = w;
         g_win_h = h;
         g_win_size_given = 1;
      } else if (strcmp(a, "-10bit") == 0) { /* -window 的 BitBlt 项后备缓冲用 R10G10B10A2_UNORM */
         g_win_r10 = 1;
      } else if (strcmp(a, "-winhang") == 0) { /* -window 的 BitBlt 项在第 N+1 帧加一个挂死的 draw；可选 N */
         g_winhang = 1;
         if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') {
            g_winhang_at = (uint32_t)strtoul(argv[++i], NULL, 10);
         }
      } else if (strcmp(a, "-donotwait") == 0) { /* Map DO_NOT_WAIT 判据 */
         g_donotwait = 1;
      } else if (strcmp(a, "-d2dtext") == 0) { /* D2D / DirectWrite 文字链判据 */
         g_d2dtext = 1;
      } else if (strcmp(a, "-fl10") == 0) { /* 仅试 FL 10_0（电脑上复刻开发板上 Mali 的档） */
         g_fl10 = 1;
      } else if (strcmp(a, "-appsel") == 0) { /* 真实应用选卡诊断 */
         g_appsel = 1;
      } else if (strcmp(a, "-fl101") == 0) { /* FL 10_1 能力判据 */
         g_fl101 = 1;
      } else if (strcmp(a, "-ms16") == 0) { /* 与 -fl101 同用：另判 16x */
         g_fl_ms16 = 1;
      } else if (strcmp(a, "-swdll") == 0 && i + 1 < argc) { /* 设备建在软件 UMD 上 */
         g_swdll = argv[++i];
      } else if (strcmp(a, "-dcomp") == 0) { /* 三类交换链；可选 frames / holdsec（同 -window 写法） */
         g_dcomp = 1;
         if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') {
            g_dc_frames = (uint32_t)strtoul(argv[++i], NULL, 10);
            if (g_dc_frames == 0 || g_dc_frames > 100000u) {
               usage();
               return EXIT_USAGE;
            }
            if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') {
               uint32_t hold_s = (uint32_t)strtoul(argv[++i], NULL, 10);
               if (hold_s > 3600u) {
                  usage();
                  return EXIT_USAGE;
               }
               g_dc_hold_ms = hold_s * 1000u;
            }
         }
      } else if (strcmp(a, "-gs") == 0) { /* 几何着色器判据 */
         g_gs = 1;
      } else if (strcmp(a, "-so") == 0) { /* 不带 GS 的流输出的组合判据 */
         g_so = 1;
      } else if (strcmp(a, "-query") == 0) { /* 查询与谓词的组合判据 */
         g_query = 1;
      } else if (strcmp(a, "-offer") == 0) { /* DXGI 让出与收回探针 */
         g_offer = 1;
      } else if (strcmp(a, "-presentcaps") == 0) { /* 零拷贝两条路的能力探针 */
         g_presentcaps = 1;
      } else if (strcmp(a, "-d3d111") == 0) { /* D3D11.1 接口探针 */
         g_d3d111 = 1;
      } else if (strcmp(a, "-dflip") == 0) { /* 直接翻转的屏上探针 */
         g_dflip = 1;
      } else if (strcmp(a, "-hwfq") == 0) { /* 硬件翻转队列的排队探针 */
         g_hwfq = 1;
      } else if (strcmp(a, "-cancel") == 0) { /* -hwfq：段 3 之后另运行呈现管理器的取消一段 */
         g_hwfq_cancel = 1;
      } else if (strcmp(a, "-vrr") == 0) { /* 带撕裂许可的直接翻转，四档帧率轮换 */
         g_vrr = 1;
      } else if (strcmp(a, "-pdur") == 0) { /* 呈现时长的查询与设置 */
         g_pdur = 1;
      } else if (strcmp(a, "-oneframe") == 0) { /* 仅交一帧的窗口，屏上取点 */
         g_oneframe = 1;
      } else if (strcmp(a, "-mpo") == 0) { /* 叠加平面的屏上探针 */
         g_mpo = 1;
      } else if (strcmp(a, "-mpoyuv") == 0) { /* YUV 合成交换链的屏上探针 */
         g_mpoyuv = 1;
      } else if (strcmp(a, "-dswap") == 0) { /* DXGI 解码交换链的屏上探针 */
         g_dswap = 1;
      } else if (strcmp(a, "-slices") == 0 && i + 1 < argc) { /* -dswap：解码纹理数组的层数 */
         char *end = NULL;
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != 0 || v < (long)DSWAP_SLICES_MIN || v > (long)DSWAP_SLICES_MAX) {
            printf("ERROR: -slices takes %u..%u (got \"%s\")\n", DSWAP_SLICES_MIN, DSWAP_SLICES_MAX, argv[i]);
            usage();
            return EXIT_USAGE;
         }
         g_dswap_slices = (uint32_t)v;
         g_dswap_args = 1;
      } else if (strcmp(a, "-fmt") == 0 && i + 1 < argc) { /* -mpoyuv：交换链格式 */
         const char *v = argv[++i];
         if (strcmp(v, "nv12") == 0) {
            g_mpoyuv_yuy2 = 0;
         } else if (strcmp(v, "yuy2") == 0) {
            g_mpoyuv_yuy2 = 1;
         } else {
            printf("ERROR: -fmt takes nv12 or yuy2 (got \"%s\")\n", v);
            usage();
            return EXIT_USAGE;
         }
         g_mpoyuv_args = 1;
      } else if (strcmp(a, "-cs") == 0 && i + 1 < argc) { /* -mpoyuv / -dswap：交换链与视频处理器输出的颜色空间 */
         char *end = NULL;
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != 0 || v < 0 || v > (long)MPOYUV_CS_MAX) {
            printf("ERROR: -cs takes 0..%d (got \"%s\")\n", (int)MPOYUV_CS_MAX, argv[i]);
            usage();
            return EXIT_USAGE;
         }
         g_mpoyuv_cs = (uint32_t)v;
         g_dswap_cs = (uint32_t)v;
         g_cs_args = 1;
      } else if (strcmp(a, "-hdr10") == 0) { /* HDR10 输出的屏上探针 */
         g_hdr10 = 1;
      } else if (strcmp(a, "-fsfront") == 0) { /* 独占全屏主表面的读回判据 */
         g_fsfront = 1;
      } else if (strcmp(a, "-wsicaps") == 0) { /* HDR / 10 位交换链、呈现等待与独占全屏的取证 */
         g_wsicaps = 1;
      } else if (strcmp(a, "-stereo") == 0) { /* 系统立体开放情况探针 */
         g_stereo = 1;
      } else if (strcmp(a, "-fullscreen") == 0) { /* -stereo：再运行全屏立体交换链一项 */
         g_stereo_fullscreen = 1;
      } else if (strcmp(a, "-stereochild") == 0 && i + 2 < argc) { /* 内部参数：array_share 父进程起的子进程 */
         unsigned long long chi = 0, clo = 0;
         g_stereochild = 1;
         g_stereochild_handle = strtoull(argv[++i], NULL, 16);
         if (sscanf(argv[++i], "%llx:%llx", &chi, &clo) != 2) {
            usage();
            return EXIT_USAGE;
         }
         g_stereochild_luid.HighPart = (LONG)chi;
         g_stereochild_luid.LowPart = (DWORD)clo;
      } else if (strcmp(a, "-display") == 0 && i + 1 < argc) { /* -mpo / -hdr10：显示器序号，从 1 起，缺省主显示器 */
         char *end = NULL;
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != 0 || v < 1 || v > 16) {
            printf("ERROR: -display takes 1..16 (got \"%s\")\n", argv[i]);
            usage();
            return EXIT_USAGE;
         }
         g_mpo_display = (int)v;
         g_disp_args = 1;
      } else if (strcmp(a, "-size") == 0 && i + 1 < argc) { /* -mpo / -mpoyuv / -wsicaps：窗口客户区尺寸 */
         unsigned w = 0, h = 0;
         char tail = 0;
         if (sscanf(argv[++i], "%ux%u%c", &w, &h, &tail) != 2 || w < 16u || h < 16u || w > 8192u || h > 8192u) {
            printf("ERROR: -size takes <width>x<height>, each 16..8192 (got \"%s\")\n", argv[i]);
            usage();
            return EXIT_USAGE;
         }
         g_mpo_w = w;
         g_mpo_h = h;
         g_wsicaps_w = w;
         g_wsicaps_h = h;
         g_size_given = 1;
      } else if (strcmp(a, "-seconds") == 0 && i + 1 < argc) { /* -mpo / -mpoyuv / -dswap：呈现秒数 */
         char *end = NULL;
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != 0 || v < 1 || v > 3600) {
            printf("ERROR: -seconds takes 1..3600 (got \"%s\")\n", argv[i]);
            usage();
            return EXIT_USAGE;
         }
         g_mpo_seconds = (uint32_t)v;
         g_dswap_seconds = (uint32_t)v;
         g_dflip_seconds = (uint32_t)v;
         g_mpo_args = 1;
      } else if (strcmp(a, "-hold") == 0 && i + 1 < argc) { /* -mpo / -mpoyuv / -hdr10：静止段秒数（-mpo 的 0 仅交一帧） */
         char *end = NULL;
         const long v = strtol(argv[++i], &end, 10);
         if (end == argv[i] || *end != 0 || v < 0 || v > 3600) {
            printf("ERROR: -hold takes 0..3600 (got \"%s\")\n", argv[i]);
            usage();
            return EXIT_USAGE;
         }
         g_mpo_hold = (uint32_t)v;
         g_hdr10_hold = (uint32_t)v;
         g_disp_args = 1;
         g_hold_args = 1;
      } else if (strcmp(a, "-scaled") == 0) { /* -mpo / -dswap：交换链取窗口的一半大小 */
         g_mpo_scaled = 1;
         g_mpo_args = 1;
      } else if (strcmp(a, "-longwin") == 0 && i + 1 < argc) { /* 长时窗口的墙钟秒数 */
         char *end = NULL;
         const unsigned long v = strtoul(argv[++i], &end, 10);
         if (end == argv[i] || *end != 0 || v < 1 || v > LONGWIN_MAX_SECONDS) {
            printf("ERROR: -longwin takes 1..%u seconds (got \"%s\")\n", LONGWIN_MAX_SECONDS, argv[i]);
            usage();
            return EXIT_USAGE;
         }
         g_longwin = 1;
         g_longwin_seconds = (uint32_t)v;
      } else if (strcmp(a, "-pressure") == 0 && i + 1 < argc) { /* -offer 的压力 MiB（0～4096） */
         char *end = NULL;
         const unsigned long v = strtoul(argv[++i], &end, 10);
         if (end == argv[i] || *end != 0 || v > 4096) {
            printf("ERROR: -pressure takes an integer MiB value 0..4096 (got \"%s\")\n", argv[i]);
            usage();
            return EXIT_USAGE;
         }
         g_offer_pressure_mib = (unsigned)v;
         g_offer_pressure_given = 1;
      } else if (strcmp(a, "-warp") == 0) { /* 选 WARP 适配器（vendor 0x1414 device 0x008c） */
         g_warp = 1;
      } else if (strcmp(a, "-selftest-crash") == 0) { /* 仅验证崩溃取证，不运行测试套 */
         g_selftest_crash = 1;
      } else if (strcmp(a, "-appsel-one") == 0 && i + 1 < argc) { /* 内部参数：-appsel 父进程起的子进程 */
         const char *v = argv[++i];
         if (v[0] < '0' || v[0] > '9') {
            usage();
            return EXIT_USAGE;
         }
         g_appsel_one = (int)strtol(v, NULL, 10);
      } else if (strcmp(a, "-sharechild") == 0 && i + 3 < argc) { /* 内部参数：父进程起的子进程 */
         unsigned long long chi = 0, clo = 0;
         g_sharechild_kind = argv[++i];
         g_sharechild_handle = strtoull(argv[++i], NULL, 16);
         if (sscanf(argv[++i], "%llx:%llx", &chi, &clo) != 2) {
            usage();
            return EXIT_USAGE;
         }
         g_sharechild_luid.HighPart = (LONG)chi;
         g_sharechild_luid.LowPart = (DWORD)clo;
         if (i + 1 < argc && argv[i + 1][0] >= '0' && argv[i + 1][0] <= '9') { /* 可选第 4 参 loops */
            g_sharechild_loops = (unsigned)strtoul(argv[++i], NULL, 10);
            if (g_sharechild_loops == 0) {
               usage();
               return EXIT_USAGE;
            }
         }
      } else if (strcmp(a, "-h") == 0) {
         usage();
         return 0;
      } else {
         usage();
         return EXIT_USAGE;
      }
   }

   /* 用参数白名单限制这一轮：包括其它模式的附属选项，全部在创建设备之前拒绝。 */
   if (g_aged_args && !g_agedevict) {
      printf("ERROR: -agedtarget / -agedmib require -agedevict\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_agedevict || g_agedchild) {
      for (int i = 1; i < argc; ++i) {
         const char *a = argv[i];
         if (!g_agedchild && (strcmp(a, "-agedevict") == 0 || strcmp(a, "-warp") == 0)) { continue; }
         if (!g_agedchild && (strcmp(a, "-luid") == 0 || strcmp(a, "-t") == 0 ||
                             strcmp(a, "-agedtarget") == 0 || strcmp(a, "-agedmib") == 0)) { ++i; continue; }
         if (g_agedchild && strcmp(a, "-agedchild") == 0) { i += 4; continue; }
         printf("ERROR: %s cannot be combined with %s (only -warp / -luid / -t)\n",
                a, g_agedchild ? "-agedchild" : "-agedevict");
         usage();
         return EXIT_USAGE;
      }
   }

   /* -sharechild 仅由 -share 父进程随句柄带上（单独运行没有意义）；-share 与 -hang 互斥
    * （-hang 要重建设备 / 重新运行判据，两项共享判据也不需要它）。-share-loops 仅在 -share 下有意义；
    * -window 与 -share / -hang 互斥（各占一轮完整时序）。 */
   if (g_sharechild_kind != NULL &&
       ((strcmp(g_sharechild_kind, "legacy") != 0 && strcmp(g_sharechild_kind, "nt") != 0) ||
        g_sharechild_handle == 0 || have_luid || umd_path != NULL || g_x3 || g_hang || g_share || g_window ||
        g_longwin)) {
      usage();
      return EXIT_USAGE;
   }
   if (g_share && g_hang) {
      printf("ERROR: -share and -hang are mutually exclusive\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_share_loops != 1 && !g_share) {
      printf("ERROR: -share-loops only means something with -share\n");
      usage();
      return EXIT_USAGE;
   }
   /* -sharex 自成一轮（不建窗口，可配 -warp / -luid / -t）；-sharexchild 仅由 -sharex 父进程带上 */
   if (g_sharex &&
       (g_share || g_hang || g_window || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_sharexchild_name != NULL || g_fl101 || g_dcomp || g_gs || g_so ||
        g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip || g_hwfq || g_oneframe || g_mpo || g_longwin ||
        g_selftest_crash || g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -sharex cannot be combined with other modes (only -warp / -luid / -t)\n");
      usage();
      return EXIT_USAGE;
   }
   /* -sharexfl 仅配 -sharex */
   if (g_sharexfl != 0 && !g_sharex) {
      printf("ERROR: -sharexfl only means something with -sharex\n");
      usage();
      return EXIT_USAGE;
   }
   /* -displayable 自成一轮（不建窗口、不上屏，可配 -warp / -luid / -t） */
   if (g_displayable &&
       (g_share || g_hang || g_window || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_sharex || g_sharexchild_name != NULL || g_fl101 || g_dcomp || g_gs ||
        g_so || g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip || g_hwfq || g_oneframe || g_mpo || g_longwin ||
        g_selftest_crash || g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -displayable cannot be combined with other modes (only -warp / -luid / -t)\n");
      usage();
      return EXIT_USAGE;
   }
   /* -rotate 自成一轮；集中列出全部模式，避免各组同时运行。 */
   if (g_rotate &&
       (g_share || g_hang || g_window || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_sharex || g_sharexchild_name != NULL || g_displayable || g_fl101 ||
        g_dcomp || g_gs || g_so || g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip || g_hwfq || g_oneframe ||
        g_mpo || g_hdr10 || g_longwin || g_fsfront || g_selftest_crash || g_swdll != NULL || umd_path != NULL ||
        g_x3 || g_fl10)) {
      printf("ERROR: -rotate cannot be combined with other modes (only -warp / -luid / -t)\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_sharexchild_name != NULL &&
       (g_share || g_hang || g_sharex || g_window || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so || g_query || g_offer || g_presentcaps ||
        g_d3d111 || g_dflip || g_hwfq || g_oneframe || g_mpo || g_longwin || g_selftest_crash || g_swdll != NULL ||
        have_luid || g_warp ||
        umd_path != NULL || g_x3 || g_fl10)) {
      usage();
      return EXIT_USAGE;
   }
   if (g_window && (g_share || g_hang)) {
      printf("ERROR: -window cannot be combined with -share / -hang\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_win_size_given && !g_window && !g_longwin) {
      printf("ERROR: -winsize only means something with -window / -longwin\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_win_r10 && !g_window) {
      printf("ERROR: -10bit only means something with -window\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_winhang && !g_window) {
      printf("ERROR: -winhang only means something with -window\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_winhang && g_winhang_at >= g_win_frames) {
      printf("ERROR: -winhang %u needs more than %u frames (-window %u)\n", g_winhang_at, g_winhang_at, g_win_frames);
      usage();
      return EXIT_USAGE;
   }
   if (g_winhang && g_warp) {
      /* WARP 在 CPU 上执行着色器，挂死的 draw 仅会让本进程空转到看门狗，不经过 GPU 的作业超时 */
      printf("ERROR: -winhang cannot be combined with -warp (the hang must reach a GPU job timeout)\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_donotwait && (g_share || g_hang || g_window || g_longwin)) {
      printf("ERROR: -donotwait cannot be combined with -share / -hang / -window / -longwin\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_d2dtext && (g_share || g_hang || g_window || g_donotwait || g_longwin)) {
      printf("ERROR: -d2dtext cannot be combined with -share / -hang / -window / -donotwait / -longwin\n");
      usage();
      return EXIT_USAGE;
   }
   /* -appsel 自成一轮（不选适配器、不运行判据项）；-appsel-one 仅由 -appsel 父进程带上 */
   if (g_appsel && (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || umd_path != NULL ||
                    have_luid || g_x3)) {
      printf("ERROR: -appsel cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-umd / -luid / -x3\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_appsel_one >= 0 && (g_appsel || g_sharechild_kind != NULL || g_share || g_hang || g_window || g_longwin ||
                             g_donotwait || g_d2dtext || umd_path != NULL || have_luid || g_x3)) {
      usage();
      return EXIT_USAGE;
   }
   if (g_fl_ms16 && !g_fl101) {
      printf("ERROR: -ms16 only goes with -fl101\n");
      usage();
      return EXIT_USAGE;
   }
   /* -fl101 自成一轮；-swdll 仅配缺省套 / -d2dtext / -fl101（别的模式要真适配器 / 共享句柄 / 窗口） */
   if (g_fl101 && (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel ||
                   g_appsel_one >= 0 || g_sharechild_kind != NULL)) {
      printf("ERROR: -fl101 cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_swdll != NULL && (g_share || g_hang || g_window || g_longwin || g_donotwait || g_appsel ||
                           g_appsel_one >= 0 || g_sharechild_kind != NULL || g_x3)) {
      printf("ERROR: -swdll only goes with the default suite, -d2dtext, -fl101, -gs, -so, -query, -offer or -d3d111\n");
      usage();
      return EXIT_USAGE;
   }
   /* -dcomp 自成一轮（要真适配器与交互桌面）；-swdll 的软件设备没有交换链的去处，不配 */
   if (g_dcomp && (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel ||
                   g_appsel_one >= 0 || g_sharechild_kind != NULL || g_fl101 || g_swdll != NULL)) {
      printf("ERROR: -dcomp cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -swdll\n");
      usage();
      return EXIT_USAGE;
   }
   /* -gs 自成一轮（可带 -swdll / -warp / -luid / -fl10）；-warp 是选适配器的另一种写法，与 -luid / -swdll 互斥 */
   if (g_gs && (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel ||
                g_appsel_one >= 0 || g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_query)) {
      printf("ERROR: -gs cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -query\n");
      usage();
      return EXIT_USAGE;
   }
   /* -so 与 -gs 同口径（可带 -swdll / -warp / -luid / -fl10），两者互斥 */
   if (g_so && (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel ||
                g_appsel_one >= 0 || g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_query)) {
      printf("ERROR: -so cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -gs / -query\n");
      usage();
      return EXIT_USAGE;
   }
   /* -query 与 -gs / -so 同口径（可带 -swdll / -warp / -luid / -fl10） */
   if (g_query && (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel ||
                   g_appsel_one >= 0 || g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so)) {
      printf("ERROR: -query cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -gs / -so\n");
      usage();
      return EXIT_USAGE;
   }
   /* -offer 自成一轮（FL 10_1）；仅配 -warp / -luid / -t，其余模式都不配；-pressure 仅随 -offer。
    * -swdll 放行：离屏判据，电脑上配 RK_D3D10_FAKE_SCREEN=pan10 复现 11.1 接口路径 */
   if (g_offer && (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel ||
                   g_appsel_one >= 0 || g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so || g_query ||
                   umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -offer cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -gs / -so / -query / -umd / -x3 / -fl10\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_offer_pressure_given && !g_offer) {
      printf("ERROR: -pressure only means something with -offer\n");
      usage();
      return EXIT_USAGE;
   }
   /* -presentcaps 自成一轮；仅配 -warp / -luid / -t，其余模式（含 -offer）都不配 */
   if (g_presentcaps &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so || g_query || g_offer || g_swdll != NULL ||
        umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -presentcaps cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -gs / -so / -query / -offer / -swdll / -umd / -x3 / -fl10\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_warp && (have_luid || g_swdll != NULL || g_appsel || g_appsel_one >= 0 || g_sharechild_kind != NULL)) {
      printf("ERROR: -warp cannot be combined with -luid / -swdll / -appsel\n");
      usage();
      return EXIT_USAGE;
   }
   /* -d3d111 自成一轮；仅配 -warp / -luid / -t，其余模式（含 -offer / -presentcaps）都不配。
    * -swdll 放行：离屏判据，电脑上配 RK_D3D10_FAKE_SCREEN=pan10 复现 11.1 接口路径 */
   if (g_d3d111 &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so || g_query || g_offer || g_presentcaps ||
        umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -d3d111 cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -gs / -so / -query / -offer / -presentcaps / -umd / -x3 / -fl10\n");
      usage();
      return EXIT_USAGE;
   }
   /* -dflip 自成一轮（要交互桌面）；仅配 -warp / -luid / -swdll / -t */
   if (g_dflip &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so || g_query || g_offer || g_presentcaps ||
        g_d3d111 || g_hwfq || umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -dflip cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -gs / -so / -query / -offer / -presentcaps / -d3d111 / -umd / -x3 / -fl10\n");
      usage();
      return EXIT_USAGE;
   }
   /* -hwfq 自成一轮（要交互桌面）；仅配 -warp / -luid / -t。集中列出全部模式，避免各组同时运行 */
   if (g_hwfq &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_sharex || g_sharexchild_name != NULL || g_displayable || g_fl101 || g_dcomp ||
        g_gs || g_so || g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip || g_dswap || g_oneframe || g_mpo ||
        g_mpoyuv || g_hdr10 || g_rotate || g_fsfront || g_wsicaps || g_selftest_crash || g_swdll != NULL ||
        umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -hwfq cannot be combined with other modes (only -warp / -luid / -t)\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_hwfq_cancel && !g_hwfq) {
      printf("ERROR: -cancel only means something with -hwfq\n");
      usage();
      return EXIT_USAGE;
   }
   /* -vrr 自成一轮（要交互桌面与带撕裂许可的交换链）；仅配 -warp / -luid / -t 与它自己的 -seconds。
    * 集中列出全部模式，避免各组同时运行 */
   if (g_vrr &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_sharex || g_sharexchild_name != NULL || g_displayable || g_fl101 || g_dcomp ||
        g_gs || g_so || g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip || g_hwfq || g_dswap || g_oneframe ||
        g_mpo || g_mpoyuv || g_hdr10 || g_rotate || g_fsfront || g_wsicaps || g_selftest_crash || g_pdur ||
        g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -vrr cannot be combined with other modes (only -warp / -luid / -t and its own -seconds)\n");
      usage();
      return EXIT_USAGE;
   }
   /* -pdur 自成一轮（要交互桌面）；仅配 -warp / -luid / -t 与它自己的 -seconds。集中列出全部模式 */
   if (g_pdur &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_sharex || g_sharexchild_name != NULL || g_displayable || g_fl101 || g_dcomp ||
        g_gs || g_so || g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip || g_hwfq || g_dswap || g_oneframe ||
        g_mpo || g_mpoyuv || g_hdr10 || g_rotate || g_fsfront || g_wsicaps || g_selftest_crash || g_vrr ||
        g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -pdur cannot be combined with other modes (only -warp / -luid / -t and its own -seconds)\n");
      usage();
      return EXIT_USAGE;
   }
   /* -oneframe 自成一轮（要交互桌面与真适配器）；仅配 -warp / -luid / -t */
   if (g_oneframe &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so || g_query || g_offer || g_presentcaps ||
        g_d3d111 || g_dflip || g_hwfq || g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -oneframe cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -gs / -so / -query / -offer / -presentcaps / -d3d111 / -dflip / -swdll / "
             "-umd / -x3 / -fl10\n");
      usage();
      return EXIT_USAGE;
   }
   /* -mpo 自成一轮（要交互桌面）；仅配 -warp / -luid / -t 与它自己的
    * -display / -size / -seconds / -hold / -scaled */
   if (g_mpo &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so || g_query || g_offer || g_presentcaps ||
        g_d3d111 || g_dflip || g_hwfq || g_oneframe || g_hdr10 || g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -mpo cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -gs / -so / -query / -offer / -presentcaps / -d3d111 / -dflip / -oneframe / "
             "-hdr10 / -swdll / -umd / -x3 / -fl10\n");
      usage();
      return EXIT_USAGE;
   }
   /* -mpoyuv 自成一轮（要交互桌面）；仅配 -warp / -luid / -t 与它自己的
    * -display / -size / -seconds / -hold / -scaled / -fmt / -cs。集中列出全部其它模式，避免新组与旧组混运行 */
   if (g_mpoyuv &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_sharex || g_sharexchild_name != NULL || g_displayable || g_fl101 || g_dcomp ||
        g_gs || g_so || g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip || g_hwfq || g_oneframe || g_mpo || g_hdr10 ||
        g_rotate || g_fsfront || g_selftest_crash || g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -mpoyuv cannot be combined with other modes (only -warp / -luid / -t and its own -display / "
             "-size / -seconds / -hold / -scaled / -fmt / -cs)\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_mpoyuv_args && !g_mpoyuv) {
      printf("ERROR: -fmt only means something with -mpoyuv\n");
      usage();
      return EXIT_USAGE;
   }
   /* -dswap 自成一轮（要交互桌面）；仅配 -warp / -luid / -t 与它自己的
    * -display / -seconds / -slices / -cs / -scaled。集中列出全部其它模式，避免新组与旧组混运行 */
   if (g_dswap &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_sharex || g_sharexchild_name != NULL || g_displayable || g_fl101 || g_dcomp ||
        g_gs || g_so || g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip || g_hwfq || g_oneframe || g_mpo ||
        g_mpoyuv || g_hdr10 || g_rotate || g_fsfront || g_wsicaps || g_selftest_crash || g_swdll != NULL ||
        umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -dswap cannot be combined with other modes (only -warp / -luid / -t and its own -display / "
             "-seconds / -slices / -cs / -scaled)\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_cs_args && !g_mpoyuv && !g_dswap) {
      printf("ERROR: -cs only means something with -mpoyuv / -dswap\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_dswap_args && !g_dswap) {
      printf("ERROR: -slices only means something with -dswap\n");
      usage();
      return EXIT_USAGE;
   }
   /* -dswap 的 -cs 仅有三个取值：6、7、8 各对应一组 SetColorSpace 的 YCbCr 标志 */
   if (g_dswap && g_dswap_cs != 6u && g_dswap_cs != 7u && g_dswap_cs != 8u) {
      printf("ERROR: -cs with -dswap takes 6, 7 or 8 (got %u)\n", g_dswap_cs);
      usage();
      return EXIT_USAGE;
   }
   if (g_dswap && g_hold_args) {
      printf("ERROR: -hold does not apply to -dswap (it presents layers until -seconds)\n");
      usage();
      return EXIT_USAGE;
   }
   /* -hdr10 自成一轮（要交互桌面）；仅配 -warp / -luid / -t 与它自己的 -display / -hold */
   if (g_hdr10 &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so || g_query || g_offer || g_presentcaps ||
        g_d3d111 || g_dflip || g_hwfq || g_oneframe || g_mpo || g_sharex || g_sharexchild_name != NULL || g_displayable ||
        g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10 || g_selftest_crash)) {
      printf("ERROR: -hdr10 cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -gs / -so / -query / -offer / -presentcaps / -d3d111 / -dflip / -oneframe / "
             "-mpo / -sharex / -displayable / -swdll / -umd / -x3 / -fl10 / -selftest-crash\n");
      usage();
      return EXIT_USAGE;
   }
   /* -fsfront 自成一轮（要交互桌面与真适配器）；仅配 -warp / -luid / -t */
   if (g_fsfront &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so || g_query || g_offer || g_presentcaps ||
        g_d3d111 || g_dflip || g_hwfq || g_oneframe || g_mpo || g_hdr10 || g_sharex || g_sharexchild_name != NULL ||
        g_displayable || g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10 || g_selftest_crash)) {
      printf("ERROR: -fsfront cannot be combined with -share / -hang / -window / -longwin / -donotwait / -d2dtext / "
             "-appsel / -fl101 / -dcomp / -gs / -so / -query / -offer / -presentcaps / -d3d111 / -dflip / -oneframe / "
             "-mpo / -hdr10 / -sharex / -displayable / -swdll / -umd / -x3 / -fl10 / -selftest-crash\n");
      usage();
      return EXIT_USAGE;
   }
   /* -wsicaps 自成一轮（要交互桌面）；仅配 -warp / -luid / -t 与它自己的 -size。
    * 集中列出全部其它模式，避免新组与旧组混运行。 */
   if (g_wsicaps &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_sharex || g_sharexchild_name != NULL || g_displayable || g_fl101 || g_dcomp ||
        g_gs || g_so || g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip || g_hwfq || g_oneframe || g_mpo ||
        g_mpoyuv || g_hdr10 || g_rotate || g_fsfront || g_selftest_crash || g_swdll != NULL || umd_path != NULL ||
        g_x3 || g_fl10)) {
      printf("ERROR: -wsicaps cannot be combined with other modes (only -warp / -luid / -t and its own -size)\n");
      usage();
      return EXIT_USAGE;
   }
   /* -fsfront 只认 -hold（保持段秒数），不认 -display：它只开在主显示器上 */
   if (g_fsfront && g_mpo_display != 0) {
      printf("ERROR: -display does not apply to -fsfront (it uses the primary monitor)\n");
      usage();
      return EXIT_USAGE;
   }
   if (!g_mpo && !g_mpoyuv && !g_hdr10 && !g_dswap && !g_fsfront && g_disp_args) {
      printf("ERROR: -display / -hold only mean something with -mpo / -mpoyuv / -hdr10 / -dswap (-hold also with "
             "-fsfront)\n");
      usage();
      return EXIT_USAGE;
   }
   /* -size 也给 -wsicaps 用；-seconds 随 -mpo / -mpoyuv / -dswap / -vrr / -pdur / -dflip（-dswap、-dflip 仅认 -seconds） */
   if (g_mpo_args && !g_mpo && !g_mpoyuv && !g_dswap && !g_vrr && !g_pdur && !g_dflip) {
      printf("ERROR: -seconds / -scaled only mean something with -mpo / -mpoyuv / -dswap / -vrr / -pdur / -dflip\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_mpo_scaled && !g_mpo && !g_mpoyuv && !g_dswap) {
      printf("ERROR: -scaled only means something with -mpo / -mpoyuv / -dswap\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_size_given && !g_mpo && !g_mpoyuv && !g_wsicaps) {
      printf("ERROR: -size only means something with -mpo / -mpoyuv / -wsicaps\n");
      usage();
      return EXIT_USAGE;
   }
   /* -longwin 自成一轮（要交互桌面与真适配器）；仅配 -warp / -luid / -winsize /
    * -t（-winsize 与 -window 共用，见上面的检查），其余模式与 -selftest-crash 都不配 */
   if (g_longwin &&
       (g_share || g_hang || g_window || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_fl101 || g_dcomp || g_gs || g_so || g_query || g_offer || g_presentcaps ||
        g_d3d111 || g_dflip || g_hwfq || g_oneframe || g_mpo || g_sharex || g_sharexchild_name != NULL || g_swdll != NULL ||
        umd_path != NULL || g_x3 || g_selftest_crash)) {
      printf("ERROR: -longwin cannot be combined with -share / -hang / -window / -donotwait / -d2dtext / -appsel / "
             "-fl101 / -dcomp / -gs / -so / -query / -offer / -presentcaps / -d3d111 / -dflip / -oneframe / -mpo / "
             "-sharex / -swdll / -umd / -x3 / -selftest-crash\n");
      usage();
      return EXIT_USAGE;
   }
   /* -stereo 自成一轮（查询不开窗口；-fullscreen 要交互桌面）；仅配 -warp / -luid /
    * -t 与它自己的 -fullscreen。集中列出全部其它模式，避免新组与旧组混运行 */
   if (g_stereo &&
       (g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel || g_appsel_one >= 0 ||
        g_sharechild_kind != NULL || g_sharex || g_sharexchild_name != NULL || g_displayable || g_fl101 || g_dcomp ||
        g_gs || g_so || g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip || g_hwfq || g_dswap ||
        g_vrr || g_pdur ||
        g_oneframe || g_mpo || g_mpoyuv || g_hdr10 || g_rotate || g_fsfront || g_wsicaps || g_selftest_crash ||
        g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10)) {
      printf("ERROR: -stereo cannot be combined with other modes (only -warp / -luid / -t and its own -fullscreen)\n");
      usage();
      return EXIT_USAGE;
   }
   if (g_stereo_fullscreen && !g_stereo) {
      printf("ERROR: -fullscreen only means something with -stereo\n");
      usage();
      return EXIT_USAGE;
   }
   /* -stereochild 仅由 -stereo 的 array_share 父进程随句柄带上（单独运行没有意义） */
   if (g_stereochild &&
       (g_stereo || g_share || g_hang || g_window || g_longwin || g_donotwait || g_d2dtext || g_appsel ||
        g_appsel_one >= 0 || g_sharechild_kind != NULL || g_sharex || g_sharexchild_name != NULL || g_displayable ||
        g_fl101 || g_dcomp || g_gs || g_so || g_query || g_offer || g_presentcaps || g_d3d111 || g_dflip ||
        g_hwfq || g_dswap || g_oneframe || g_mpo || g_mpoyuv || g_hdr10 || g_rotate || g_fsfront || g_wsicaps ||
        g_selftest_crash || g_swdll != NULL || umd_path != NULL || g_x3 || g_fl10 || have_luid || g_warp)) {
      usage();
      return EXIT_USAGE;
   }

   if (g_selftest_crash) {
      printf("d3d11probe %s, -selftest-crash\n", PROBE_VERSION);
      g_step = "selftest-crash (null write)";
      fflush(stdout);
      selftest_null_write();
      return EXIT_FAIL;
   }

   /* 填充每块留 250 ms，再留最多 70 s 等待与 30 s 启动、读回、收尾。 */
   if (g_agedevict) {
      const uint32_t need = 100000u + 250u * (g_aged_mib / 64u);
      if (g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -agedevict; watchdog raised to %u ms\n", g_timeout_ms, need);
         g_timeout_ms = need;
      }
      g_child_to_ms = g_timeout_ms;
   }

   /* -hang 的轮询 + 恢复要留余量：看门狗太紧会误报 TIMEOUT（退出码 4）。余量 10 s 不够
    * "缺省全套 + 等 TDR + 轮询 + 重建设备"，因此抬到 30 s */
   if (g_hang && g_timeout_ms < g_hang_to_ms + 30000) {
      printf("NOTE: -t %u ms too tight for -hang %u ms; watchdog raised to %u ms\n", g_timeout_ms, g_hang_to_ms,
             g_hang_to_ms + 30000);
      g_timeout_ms = g_hang_to_ms + 30000;
   }
   /* -share：两个子进程各占一半预算（每个 ≥ 20 s）；看门狗太紧自动抬（-hang 同款口径） */
   if (g_share && g_timeout_ms < 45000) {
      printf("NOTE: -t %u ms too tight for -share (two children); watchdog raised to 45000 ms\n", g_timeout_ms);
      g_timeout_ms = 45000;
   }
   /* -share-loops N 时每个子进程多 N 次开 / 关，按每次 100 ms 留预算（开发板上单次耗时未知，
    * 宁宽）；N == 1 不进这里 */
   if (g_share && g_share_loops > 1) {
      uint32_t need = 45000u + 2u * 100u * g_share_loops; /* g_share_loops ≤ 1e6：不溢出 */
      if (g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -share-loops %u; watchdog raised to %u ms\n", g_timeout_ms,
                g_share_loops, need);
         g_timeout_ms = need;
      }
   }
   if (g_share) {
      g_child_to_ms = g_timeout_ms / 2 - 2000;
   }
   /* -sharex 约 50 项、每项一个子进程（各自建设备），WARP 上整个约 1～2 分钟，留 180 s */
   if (g_sharex && g_timeout_ms < 180000u) {
      printf("NOTE: -t %u ms too tight for -sharex (one child per item); watchdog raised to 180000 ms\n",
             g_timeout_ms);
      g_timeout_ms = 180000u;
   }
   if (g_sharex) {
      g_child_to_ms = g_timeout_ms / 2 - 2000;
   }
   /* -window 的帧数 + 保持窗口 + 设备启动要留余量，看门狗太紧自动抬（按帧数与保持时长计算，
    * 每帧留 100 ms——板上每帧有读回 + GDI blt——再加 30 s 启动余量，至少 60 s） */
   if (g_window) {
      /* Blt + 两项 flip 模型 = 三个窗口，帧数与保持时长各算三遍（frames ≤ 1e5、hold ≤ 3600 s：不溢出） */
      uint32_t need = 30000u + 3u * (100u * g_win_frames + g_win_hold_ms);
      if (g_win_size_given) {
         /* 读回与 GDI blt 随面积变慢，每帧再加 面积/10000 ms（1920x1080 约 207 ms）；按 64 位算后封顶 */
         const uint64_t per = 100u + (uint64_t)g_win_w * g_win_h / 10000u;
         const uint64_t n64 = 30000u + 3u * (per * g_win_frames + g_win_hold_ms);
         need = n64 > 0xFFFFFFF0u ? 0xFFFFFFF0u : (uint32_t)n64;
      }
      if (need < 60000u) {
         need = 60000u;
      }
      if (g_winhang && need <= 0xFFFFFFF0u - g_hang_to_ms - 30000u) {
         /* 挂死那一帧的 Present 或下一帧可能等到系统判超时、复位之后才返回：按 -hang 的口径再留余量 */
         need += g_hang_to_ms + 30000u;
      }
      if (g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -window (%u frames + %u ms hold); watchdog raised to %u ms\n",
                g_timeout_ms, g_win_frames, g_win_hold_ms, need);
         g_timeout_ms = need;
      }
   }
   /* -dcomp 三个窗口，帧数与保持时长各算三遍，每帧留 100 ms（板上 hwnd BitBlt 项每帧 GDI 读回），再加 30 s 启动 /
    * BGRA 设备余量，至少 60 s（frames ≤ 1e5、hold ≤ 3600 s：不溢出） */
   if (g_dcomp) {
      uint32_t need = 30000u + 3u * (100u * g_dc_frames + g_dc_hold_ms + 2000u);
      if (need < 60000u) {
         need = 60000u;
      }
      if (g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -dcomp (%u frames + %u ms hold); watchdog raised to %u ms\n", g_timeout_ms,
                g_dc_frames, g_dc_hold_ms, need);
         g_timeout_ms = need;
      }
   }
   /* -donotwait 两遍 GPU 长活 + 1024x1024 逐像素核对，留余量（WARP 软件光栅慢） */
   if (g_donotwait && g_timeout_ms < 120000u) {
      printf("NOTE: -t %u ms too tight for -donotwait; watchdog raised to 120000 ms\n", g_timeout_ms);
      g_timeout_ms = 120000u;
   }
   /* -d2dtext 起两个设备 + 5 个隔离项 + 3 段真 D2D 文字（WARP 上软件光栅慢），留余量 */
   if (g_d2dtext && g_timeout_ms < 120000u) {
      printf("NOTE: -t %u ms too tight for -d2dtext; watchdog raised to 120000 ms\n", g_timeout_ms);
      g_timeout_ms = 120000u;
   }
   /* -fl101 两台设备 + 10 项、-swdll 的软件光栅都慢，留余量 */
   if ((g_fl101 || g_swdll != NULL) && g_timeout_ms < 120000u) {
      printf("NOTE: -t %u ms too tight for -fl101 / -swdll; watchdog raised to 120000 ms\n", g_timeout_ms);
      g_timeout_ms = 120000u;
   }
   /* -gs 十九项，板上软件档（RK_D3D10_SW=1）软件光栅慢，留余量 */
   if (g_gs && g_timeout_ms < 60000u) {
      printf("NOTE: -t %u ms too tight for -gs; watchdog raised to 60000 ms\n", g_timeout_ms);
      g_timeout_ms = 60000u;
   }
   /* -so 同 -gs */
   if (g_so && g_timeout_ms < 60000u) {
      printf("NOTE: -t %u ms too tight for -so; watchdog raised to 60000 ms\n", g_timeout_ms);
      g_timeout_ms = 60000u;
   }
   /* -query 的时间戳项画全屏重片元（按量放大到 GPU 约 8 ms），软件档（RK_D3D10_SW=1）也慢，同 -gs / -so */
   if (g_query && g_timeout_ms < 60000u) {
      printf("NOTE: -t %u ms too tight for -query; watchdog raised to 60000 ms\n", g_timeout_ms);
      g_timeout_ms = 60000u;
   }
   /* -appsel 每项一个子进程（每个 ≤ 20 s），看门狗太紧自动抬到 10 min（板上 5 个适配器 = 27 项，实际每项约 1 s） */
   /* -offer 三张大纹理的建 / 填 / 读回 + 压力块逐张清屏（每 MiB 留 100 ms），软件档也慢 */
   if (g_offer) {
      const uint32_t need = 60000u + 100u * g_offer_pressure_mib;
      if (g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -offer (pressure %u MiB); watchdog raised to %u ms\n", g_timeout_ms,
                g_offer_pressure_mib, need);
         g_timeout_ms = need;
      }
   }
   /* -presentcaps 的 8 MiB staging 图样 + 20 次带事件查询的 1920x1080 拷贝 + 8 MiB 读回比对，
    * WARP / 软件档慢，同 -offer 抬到 60 s */
   if (g_presentcaps && g_timeout_ms < 60000u) {
      printf("NOTE: -t %u ms too tight for -presentcaps; watchdog raised to 60000 ms\n", g_timeout_ms);
      g_timeout_ms = 60000u;
   }
   /* -d3d111 四项判据含两次绘制与三次读回，WARP 软件光栅慢，同 -presentcaps 抬到 60 s */
   if (g_d3d111 && g_timeout_ms < 60000u) {
      printf("NOTE: -t %u ms too tight for -d3d111; watchdog raised to 60000 ms\n", g_timeout_ms);
      g_timeout_ms = 60000u;
   }
   /* -rotate 有 18 帧、视频处理器与多次 staging 读回，WARP 上同样留 60 s。 */
   if (g_rotate && g_timeout_ms < 60000u) {
      printf("NOTE: -t %u ms too tight for -rotate; watchdog raised to 60000 ms\n", g_timeout_ms);
      g_timeout_ms = 60000u;
   }
   /* -stereo -fullscreen 进出全屏 + 呈现 120 帧（24 Hz 立体模式约 5 s），
    * 查询本身很快；array_share 子进程超时的口径与 -share 相同（在抬看门狗之后算） */
   if (g_stereo_fullscreen && g_timeout_ms < 30000u) {
      printf("NOTE: -t %u ms too tight for -stereo -fullscreen (fullscreen switch and 120 frames); watchdog raised "
             "to 30000 ms\n",
             g_timeout_ms);
      g_timeout_ms = 30000u;
   }
   if (g_stereo) {
      g_child_to_ms = g_timeout_ms / 2 - 2000;
   }
   /* -dflip 三段各约 2 秒（第 1 段可由 -seconds 加长），加建窗口 / 交换链与撤窗，至少 30 s 加第 1 段的秒数 */
   if (g_dflip) {
      const uint32_t need = 30000u + 1000u * g_dflip_seconds;
      if (g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -dflip (three segments, the first %u s); watchdog raised to %u ms\n",
                g_timeout_ms, g_dflip_seconds ? g_dflip_seconds : DFLIP_SEG_MS / 1000u, need);
         g_timeout_ms = need;
      }
   }
   /* -hwfq 两段各约 3 秒加段 3 的 6 帧，加建窗口 / 交换链与撤窗，至少 30 s；-cancel 另加约 4 s 的一段，至少 45 s */
   if (g_hwfq && !g_hwfq_cancel && g_timeout_ms < 30000u) {
      printf("NOTE: -t %u ms too tight for -hwfq (two 3 s segments); watchdog raised to 30000 ms\n", g_timeout_ms);
      g_timeout_ms = 30000u;
   }
   if (g_hwfq && g_hwfq_cancel && g_timeout_ms < 45000u) {
      printf("NOTE: -t %u ms too tight for -hwfq -cancel (two 3 s segments and the cancel segment); watchdog raised "
             "to 45000 ms\n",
             g_timeout_ms);
      g_timeout_ms = 45000u;
   }
   /* -vrr 四档各 -seconds 秒，加建窗口 / 交换链与撤窗，至少 30 s */
   if (g_vrr) {
      uint64_t need = 30000ull + 4000ull * (uint64_t)g_mpo_seconds;
      if (need > 0xFFFFFFF0ull) {
         need = 0xFFFFFFF0ull;
      }
      if ((uint64_t)g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -vrr (four bands of %u s); watchdog raised to %llu ms\n", g_timeout_ms,
                g_mpo_seconds, (unsigned long long)need);
         g_timeout_ms = (uint32_t)need;
      }
   }
   /* -pdur 的 24 帧每秒段按秒数算，加四次查询、建窗口 / 交换链与撤窗，至少 30 s */
   if (g_pdur) {
      uint64_t need = 30000ull + 1000ull * (uint64_t)g_mpo_seconds;
      if (need > 0xFFFFFFF0ull) {
         need = 0xFFFFFFF0ull;
      }
      if ((uint64_t)g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -pdur (%u s at 24 fps); watchdog raised to %llu ms\n", g_timeout_ms,
                g_mpo_seconds, (unsigned long long)need);
         g_timeout_ms = (uint32_t)need;
      }
   }
   /* -oneframe 三幅各约 1.1 秒，加建窗口 / 交换链 / 编着色器与撤窗，同 -dflip 至少 30 s */
   if (g_oneframe && g_timeout_ms < 30000u) {
      printf("NOTE: -t %u ms too tight for -oneframe (three 1.1 s pictures); watchdog raised to 30000 ms\n",
             g_timeout_ms);
      g_timeout_ms = 30000u;
   }
   /* -mpo 的移动段与静止段按秒数算，加建窗口 / 交换链与撤窗，至少 30 s */
   if (g_mpo) {
      uint64_t need = 30000ull + 1000ull * ((uint64_t)g_mpo_seconds + (uint64_t)g_mpo_hold);
      if (need > 0xFFFFFFF0ull) {
         need = 0xFFFFFFF0ull;
      }
      if ((uint64_t)g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -mpo (%u s moving + %u s still); watchdog raised to %llu ms\n",
                g_timeout_ms, g_mpo_seconds, g_mpo_hold, (unsigned long long)need);
         g_timeout_ms = (uint32_t)need;
      }
   }
   /* -mpoyuv 的移动段与静止段按秒数算，加建窗口 / 交换链与撤窗，至少 30 s */
   if (g_mpoyuv) {
      uint64_t need = 30000ull + 1000ull * ((uint64_t)g_mpo_seconds + (uint64_t)g_mpo_hold);
      if (need > 0xFFFFFFF0ull) {
         need = 0xFFFFFFF0ull;
      }
      if ((uint64_t)g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -mpoyuv (%u s moving + %u s still); watchdog raised to %llu ms\n",
                g_timeout_ms, g_mpo_seconds, g_mpo_hold, (unsigned long long)need);
         g_timeout_ms = (uint32_t)need;
      }
   }
   /* -dswap 的呈现秒数按 500 ms 一次交帧算，加建窗口 / 交换链与撤窗，至少 30 s */
   if (g_dswap) {
      uint64_t need = 30000ull + 1000ull * (uint64_t)g_dswap_seconds;
      if (need > 0xFFFFFFF0ull) {
         need = 0xFFFFFFF0ull;
      }
      if ((uint64_t)g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -dswap (%u s); watchdog raised to %llu ms\n", g_timeout_ms,
                g_dswap_seconds, (unsigned long long)need);
         g_timeout_ms = (uint32_t)need;
      }
   }
   /* -hdr10 的静止画面按 -hold 秒数算，加建窗口 / 交换链与撤窗，至少 30 s */
   if (g_hdr10) {
      uint64_t need = 30000ull + 1000ull * (uint64_t)g_hdr10_hold;
      if (need > 0xFFFFFFF0ull) {
         need = 0xFFFFFFF0ull;
      }
      if ((uint64_t)g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -hdr10 (%u s); watchdog raised to %llu ms\n", g_timeout_ms,
                g_hdr10_hold, (unsigned long long)need);
         g_timeout_ms = (uint32_t)need;
      }
   }
   if (g_appsel && g_timeout_ms < 600000u) {
      printf("NOTE: -t %u ms too tight for -appsel (one child per item); watchdog raised to 600000 ms\n", g_timeout_ms);
      g_timeout_ms = 600000u;
   }
   /* -wsicaps 五段共 500 多帧、两次进出全屏与若干 3 s 停留，加建窗 / 撤窗，
    * 至少 180 s（板上判据给的就是 -t 180000） */
   if (g_wsicaps && g_timeout_ms < 180000u) {
      printf("NOTE: -t %u ms too tight for -wsicaps (five segments); watchdog raised to 180000 ms\n", g_timeout_ms);
      g_timeout_ms = 180000u;
   }
   /* -longwin 按墙钟秒数运行，加建窗 / 撤窗与最多几次重建设备的余量。
    * 不抬高的话 120 s 会被缺省 20 s 看门狗杀掉。 */
   if (g_longwin) {
      uint64_t need = 120000ull + 1000ull * (uint64_t)g_longwin_seconds;
      if (need > 0xFFFFFFF0ull) {
         need = 0xFFFFFFF0ull;
      }
      if ((uint64_t)g_timeout_ms < need) {
         printf("NOTE: -t %u ms too tight for -longwin (%u s); watchdog raised to %llu ms\n", g_timeout_ms,
                g_longwin_seconds, (unsigned long long)need);
         g_timeout_ms = (uint32_t)need;
      }
   }
   /* 子进程角色：无看门狗 / 无横幅（单行纪律），停止响应时由父进程限时收割 */
   if (g_agedchild) {
      return run_aged_child(g_aged_handle, &g_aged_luid);
   }
   if (g_sharechild_kind != NULL) {
      return run_share_child(g_sharechild_kind, g_sharechild_handle, &g_sharechild_luid, g_sharechild_loops);
   }
   if (g_sharexchild_name != NULL) {
      return run_sharex_child(g_sharexchild_name, g_sharexchild_nt, g_sharexchild_handle, &g_sharexchild_luid,
                              g_sharexchild_hash, g_sharexchild_hashes);
   }
   if (g_appsel_one >= 0) {
      return run_appsel_one(g_appsel_one);
   }
   if (g_stereochild) {
      return run_stereo_child(g_stereochild_handle, &g_stereochild_luid); /* array_share 的子进程角色 */
   }
   CreateThread(NULL, 0, watchdog, NULL, 0, NULL);

   printf("d3d11probe %s, timeout %u ms%s%s%s%s%s%s%s%s\n", PROBE_VERSION, g_timeout_ms, have_luid ? ", -luid" : "",
          umd_path ? ", -umd" : "", g_x3 ? ", -x3" : "", g_hang ? ", -hang" : "", g_share ? ", -share" : "",
          g_window ? ", -window" : "", g_d2dtext ? ", -d2dtext" : "", g_sharex ? ", -sharex" : "");
   if (g_donotwait) {
      printf("    mode: -donotwait\n"); /* 新模式的行单独打印，其余模式的横幅不变 */
   }
   if (g_winhang) {
      printf("    mode: -winhang %u (hang draw at BitBlt frame %u of %u)\n", g_winhang_at, g_winhang_at + 1u,
             g_win_frames);
   }
   if (g_d2dtext) {
      printf("    mode: -d2dtext\n"); /* 与前一项相同：新模式单独一行，其余模式横幅逐字不变 */
   }
   if (g_fl10) {
      printf("    -fl10: only FL 10_0 is tried\n"); /* 与前一项相同口径 */
   }
   if (g_fl101) {
      printf("    mode: -fl101\n"); /* 与前一项相同口径 */
   }
   if (g_dcomp) {
      printf("    mode: -dcomp (%u frames, hold %u ms per item)\n", g_dc_frames, g_dc_hold_ms); /* 与前一项相同口径 */
      dc_dpi_aware(); /* 建任何窗口之前 */
   }
   /* -fsfront 要进出全屏、建窗口与交换链并读回一张全屏纹理，至少 30 s */
   /* 带 -hold 时另加保持段的秒数 */
   if (g_fsfront && g_timeout_ms < 30000u + 1000u * g_mpo_hold) {
      const uint32_t need = 30000u + 1000u * g_mpo_hold;
      if (g_mpo_hold > 0u) {
         printf("NOTE: -t %u ms too tight for -fsfront (fullscreen switch, %u s hold and readback); watchdog raised "
                "to %u ms\n",
                g_timeout_ms, g_mpo_hold, need);
      } else {
         printf("NOTE: -t %u ms too tight for -fsfront (fullscreen switch and readback); watchdog raised to 30000 ms\n",
                g_timeout_ms);
      }
      g_timeout_ms = need;
   }
   if (g_gs) {
      printf("    mode: -gs\n"); /* 与前一项相同口径 */
   }
   if (g_so) {
      printf("    mode: -so\n"); /* 与前一项相同口径 */
   }
   if (g_query) {
      printf("    mode: -query\n"); /* 与前一项相同口径 */
   }
   if (g_offer) {
      printf("    mode: -offer (FL 10_1, pressure %u MiB)\n", g_offer_pressure_mib); /* 与前一项相同口径 */
   }
   if (g_presentcaps) {
      printf("    mode: -presentcaps\n"); /* 与前一项相同口径：新模式单独一行，其余模式横幅逐字不变 */
   }
   if (g_d3d111) {
      printf("    mode: -d3d111\n"); /* 与前一项相同口径 */
   }
   if (g_sharex) {
      printf("    mode: -sharex\n"); /* 与前一项相同口径 */
   }
   if (g_displayable) {
      printf("    mode: -displayable\n"); /* 与前一项相同口径 */
   }
   if (g_rotate) {
      printf("    mode: -rotate (three independent composition swapchains, six frames each, no window/visual)\n");
   }
   if (g_dflip) {
      printf("    mode: -dflip (primary monitor, borderless, flip model, three segments)\n");
   }
   if (g_hwfq) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      printf("    mode: -hwfq (primary monitor, borderless, flip model, 6 buffers, two 3 s segments)\n");
      if (g_hwfq_cancel) {
         printf("    mode: -cancel (after segment 3: presentation manager, %u presents due %u-%u ms later, then "
                "CancelPresentsFrom)\n",
                HWFQC_QUEUED, HWFQC_LEAD_MS, HWFQC_LEAD_MS + HWFQC_STEP_MS * (HWFQC_QUEUED - 1u));
      }
   }
   if (g_vrr) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      printf("    mode: -vrr (primary monitor, borderless, flip model, allow tearing, 49/52/55/58 fps, %u s per band)\n",
             g_mpo_seconds);
   }
   if (g_pdur) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      printf("    mode: -pdur (primary monitor, borderless, flip model, present duration query and set, %u s at 24 fps)\n",
             g_mpo_seconds);
   }
   if (g_oneframe) {
      printf("    mode: -oneframe (BitBlt model window, one Present per picture, screen pixels %u ms after it)\n",
             ONE_SCREEN_MS);
   }
   if (g_hdr10) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      const char *dp = g_mpo_display >= 1 ? "monitor" : "primary monitor";
      if (g_mpo_display >= 1) {
         printf("    mode: -hdr10 (%s %d, full-screen window, hold %u s)\n", dp, g_mpo_display, g_hdr10_hold);
      } else {
         printf("    mode: -hdr10 (%s, full-screen window, hold %u s)\n", dp, g_hdr10_hold);
      }
   }
   if (g_mpo) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      const char *dp = g_mpo_display >= 1 ? "monitor" : "primary monitor";
      if (g_mpo_display >= 1) {
         printf("    mode: -mpo (%s %d, window %ux%u, moving %u s, still %u s, %s)\n", dp, g_mpo_display, g_mpo_w,
                g_mpo_h, g_mpo_seconds, g_mpo_hold, g_mpo_scaled ? "swapchain half size STRETCH" : "swapchain window size");
      } else {
         printf("    mode: -mpo (%s, window %ux%u, moving %u s, still %u s, %s)\n", dp, g_mpo_w, g_mpo_h,
                g_mpo_seconds, g_mpo_hold, g_mpo_scaled ? "swapchain half size STRETCH" : "swapchain window size");
      }
   }
   if (g_mpoyuv) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      const char *dp = g_mpo_display >= 1 ? "monitor" : "primary monitor";
      if (g_mpo_display >= 1) {
         printf("    mode: -mpoyuv (%s %d, window %ux%u, %s, color space %u, moving %u s, still %u s)\n", dp,
                g_mpo_display, g_mpo_w, g_mpo_h, g_mpoyuv_yuy2 ? "YUY2" : "NV12", g_mpoyuv_cs, g_mpo_seconds,
                g_mpo_hold);
      } else {
         printf("    mode: -mpoyuv (%s, window %ux%u, %s, color space %u, moving %u s, still %u s)\n", dp, g_mpo_w,
                g_mpo_h, g_mpoyuv_yuy2 ? "YUY2" : "NV12", g_mpoyuv_cs, g_mpo_seconds, g_mpo_hold);
      }
   }
   if (g_dswap) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      const char *dp = g_mpo_display >= 1 ? "monitor" : "primary monitor";
      if (g_mpo_display >= 1) {
         printf("    mode: -dswap (%s %d, window %ux%u, %u slices, color space %u, %u s, %s)\n", dp, g_mpo_display,
                DSWAP_WIN_W, DSWAP_WIN_H, g_dswap_slices, g_dswap_cs, g_dswap_seconds,
                g_mpo_scaled ? "texture half size" : "texture window size");
      } else {
         printf("    mode: -dswap (%s, window %ux%u, %u slices, color space %u, %u s, %s)\n", dp, DSWAP_WIN_W,
                DSWAP_WIN_H, g_dswap_slices, g_dswap_cs, g_dswap_seconds,
                g_mpo_scaled ? "texture half size" : "texture window size");
      }
   }
   if (g_longwin) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      printf("    mode: -longwin (%u s, window %ux%u, static picture, rebuilds on device removal)\n",
             g_longwin_seconds, g_win_w, g_win_h);
   }
   if (g_fsfront) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      printf("    mode: -fsfront (exclusive fullscreen, blt model, one still frame, readback variants)\n");
   }
   if (g_wsicaps) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      printf("    mode: -wsicaps (window %ux%u, shared textures, composition and window swapchains, "
             "fullscreen, DirectComposition)\n",
             g_wsicaps_w, g_wsicaps_h);
   }
   if (g_stereo) {
      /* 新模式单独一行，其余模式横幅逐字不变 */
      printf("    mode: -stereo (%s)\n",
             g_stereo_fullscreen ? "queries + fullscreen stereo swapchain" : "queries only, no window");
   }
   if (g_warp) {
      printf("    -warp: adapter = Microsoft Basic Render Driver (vendor 0x1414 device 0x008c)\n");
   }
   if (g_swdll != NULL) {
      /* PC 上的 x64 d3d10umd 编进了 panfrost，没有我们的 KMD 时要切软件屏 */
      char sw[8];
      DWORD n = GetEnvironmentVariableA("RK_D3D10_SW", sw, sizeof(sw));
      if (n == 0 || n >= sizeof(sw)) {
         SetEnvironmentVariableA("RK_D3D10_SW", "1");
         printf("    -swdll: %s (RK_D3D10_SW=1 set for this process)\n", g_swdll);
      } else {
         printf("    -swdll: %s (RK_D3D10_SW=%s)\n", g_swdll, sw);
      }
      step_begin("swdll LoadLibrary");
      g_swmod = LoadLibraryA(g_swdll);
      if (g_swmod == NULL) {
         step_fail("LoadLibraryA failed");
         printf("ERROR: GetLastError() = %lu\n", (unsigned long)GetLastError());
         result(EXIT_NO_ADAPTER, "none");
         return EXIT_NO_ADAPTER;
      }
      step_ok();
   }
   if (g_appsel) {
      printf("    mode: -appsel\n"); /* 与前一项相同口径：新模式单独一行，其余模式横幅逐字不变 */
      print_session();
      return run_appsel();
   }
   print_session();
   if (g_x3) {
      /* 在任何 CreateDevice（-umd 伪造的与 D3D11CreateDevice 真的）之前给本进程设环境变量（值为 1） */
      SetEnvironmentVariableA("RK_X3", "1");
      printf("    x3: RK_X3=1 set for this process (UMD entry log: C:\\rock5t\\tmp\\d3d10umd-%lu.log)\n",
             (unsigned long)GetCurrentProcessId());
   }
   if (umd_path) {
      printf("    umd dll: %s (entry log on the board: C:\\rock5t\\tmp\\d3d10umd-%lu.log)\n", umd_path,
             (unsigned long)GetCurrentProcessId());
   }

   if (umd_path) {
      probe_umd(umd_path);
   }

   /* DXGI 枚举与选适配器 */
   step_begin("CreateDXGIFactory1");
   IDXGIFactory1 *factory = NULL;
   HRESULT hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&factory);
   if (FAILED(hr) || !factory) {
      step_fail("CreateDXGIFactory1 failed");
      result(EXIT_DXGI, "none");
      return EXIT_DXGI;
   }
   step_ok();

   step_begin("EnumAdapters1");
   IDXGIAdapter1 *adapters[16];
   DXGI_ADAPTER_DESC1 descs[16];
   char names[16][160];
   pick_adapter picks[16];
   int n_adapters = 0;
   int sel = -1;
   for (int i = 0; i < 16; i++) {
      IDXGIAdapter1 *ad = NULL;
      if (factory->lpVtbl->EnumAdapters1(factory, i, &ad) != S_OK || !ad) {
         break;
      }
      adapters[n_adapters] = ad;
      memset(&descs[n_adapters], 0, sizeof(descs[0]));
      ad->lpVtbl->GetDesc1(ad, &descs[n_adapters]);
      wdesc_to_utf8(descs[n_adapters].Description, names[n_adapters], sizeof(names[0]));
      UINT64 vmem = descs[n_adapters].DedicatedVideoMemory;
      printf("\n    adapter[%d]: \"%s\" vendor=0x%04x device=0x%04x luid=0x%08x:0x%08x vmem=%llu MiB\n", n_adapters,
             names[n_adapters], descs[n_adapters].VendorId, descs[n_adapters].DeviceId,
             (unsigned)descs[n_adapters].AdapterLuid.HighPart, (unsigned)descs[n_adapters].AdapterLuid.LowPart,
             (unsigned long long)(vmem >> 20));
      /* 缺省选适配器要先看适配器类型（排除间接显示设备），先把类型查出来。
       * 给了 -luid 或 -warp 时不走排除规则，也就不查类型（行为不变）。 */
      memset(&picks[n_adapters], 0, sizeof(picks[0]));
      snprintf(picks[n_adapters].desc, sizeof(picks[0].desc), "%s", names[n_adapters]);
      picks[n_adapters].vendor = descs[n_adapters].VendorId;
      picks[n_adapters].luid_high = (UINT)descs[n_adapters].AdapterLuid.HighPart;
      picks[n_adapters].luid_low = (UINT)descs[n_adapters].AdapterLuid.LowPart;
      if (!have_luid && !g_warp) {
         const ULONG st_type = pick_adapter_type(descs[n_adapters].AdapterLuid, &picks[n_adapters].type_bits);
         picks[n_adapters].type_ok = (st_type == 0);
         picks[n_adapters].type_status = st_type;
      }
      if (have_luid) {
         if (descs[n_adapters].AdapterLuid.HighPart == want_luid.HighPart &&
             descs[n_adapters].AdapterLuid.LowPart == want_luid.LowPart) {
            sel = n_adapters;
         }
      } else if (g_warp) {
         if (descs[n_adapters].VendorId == 0x1414 && descs[n_adapters].DeviceId == 0x008c) {
            sel = n_adapters;
         }
      }
      n_adapters++;
   }
   printf("\n");
   if (n_adapters == 0) {
      step_fail("EnumAdapters1 returned no adapters");
   } else {
      step_ok();
   }

   /* 缺省选适配器——按适配器类型排除间接显示设备与不支持渲染的，再按
    * 名字含 RK3588 且 VendorId=0x50434b52 选；多个时取序号最小的，其余打 NOTE。
    * 规则在 tests\common\adapterpick.h。 */
   if (!have_luid && !g_warp && n_adapters > 0) {
      sel = pick_select_adapter(picks, n_adapters);
   }

   /* -presentcaps 与 -d3d111 是能力诊断 / 基线记录，电脑上没有 RK3588 的
    * 适配器也要能运行——退到第 0 个适配器（通常是主硬件 GPU）。板上有 RK3588 时照旧选中，不走这里。显式
    * 给了 -luid 时不退：点名不匹配就该失败（走下面 sel<0 分支照 -offer 口径 exit 2），悄悄换卡会测到
    * 另一块卡。 */
   if ((g_presentcaps || g_d3d111) && !have_luid && sel < 0 && n_adapters > 0) {
      sel = 0;
      printf("    NOTE: %s: no adapter matched the RK3588 rules; using adapter[0] \"%s\"\n",
             g_presentcaps ? "-presentcaps" : "-d3d111", names[0]);
   }

   if (g_swmod != NULL) {
      /* -swdll 的设备不建在列出的适配器上，不要求选中（也不计 adapter_select） */
      printf("NOTE: -swdll: devices are created with D3D_DRIVER_TYPE_SOFTWARE on %s; the adapter list is for reference\n",
             g_swdll);
      snprintf(g_adapter, sizeof(g_adapter), "swdll:%s", g_swdll);
      sel = -1;
   } else if (sel < 0) {
      /* 没选到：列表已打（上面每行一条）。给了 -umd 时设备段跳过不判 FAIL，只判握手。
       * 原条件 sel < 0 && !(umd_path && n_adapters == 0) 在"-umd 且 0 个适配器"时漏进下面，用 adapters[-1]。 */
      if (umd_path) {
         printf("NOTE: no adapter selected (-umd mode): device tests skipped, judging the handshake only\n");
         for (int i = 0; i < n_adapters; i++) {
            adapters[i]->lpVtbl->Release(adapters[i]);
         }
         factory->lpVtbl->Release(factory);
         result(g_fail ? EXIT_FAIL : EXIT_PASS, "none");
         return g_fail ? EXIT_FAIL : EXIT_PASS;
      }
      if (g_offer) {
         printf("NOTE: -offer: no adapter selected; nothing was offered (PC reference run: d3d11probe -warp -offer)\n");
      }
      if (have_luid) {
         printf("NOTE: -luid 0x%08x:0x%08x matched no adapter\n", (unsigned)want_luid.HighPart,
                (unsigned)want_luid.LowPart);
      }
      count(0, "adapter_select");
      snprintf(g_adapter, sizeof(g_adapter), "(none)");
      result(EXIT_NO_ADAPTER, "none");
      return EXIT_NO_ADAPTER;
   }

   IDXGIAdapter1 *sel_ad = NULL; /* -swdll 时为 NULL（probe_create_device 不用它） */
   if (sel >= 0) {
      snprintf(g_adapter, sizeof(g_adapter), "%s", names[sel]);
      if (!g_agedevict) { count(1, "adapter_select"); }
      sel_ad = adapters[sel];
   }

   /* FL 逐个试 */
   ID3D11Device *dev = NULL;
   ID3D11DeviceContext *ctx = NULL;
   D3D_FEATURE_LEVEL dev_fl = (D3D_FEATURE_LEVEL)0; /* 实际建成的功能等级（sharex_uav 的 SKIP 判据；
                                                     * -longwin 重建设备时也用它） */
   for (int i = 0; i < (int)(sizeof(fls) / sizeof(fls[0])); i++) {
      if (g_fl10 && fls[i] != D3D_FEATURE_LEVEL_10_0) { /* -fl10 */
         continue;
      }
      if (g_offer && fls[i] != D3D_FEATURE_LEVEL_10_1) { /* 与板上 UMD 报的接口一致 */
         continue;
      }
      if (g_sharexfl && (int)fls[i] != g_sharexfl) { /* -sharexfl 仅建这一个功能等级的设备 */
         continue;
      }
      step_begin("D3D11CreateDevice");
      printf("(FL %s) ", fl_name(fls[i]));
      ID3D11Device *d = NULL;
      ID3D11DeviceContext *c = NULL;
      D3D_FEATURE_LEVEL got = 0;
      /* 不带 -swdll 时按选中适配器 + UNKNOWN 建设备 */
      hr = probe_create_device(sel_ad, 0, &fls[i], 1, &d, &got, &c);
      printf("FL %s -> hr=0x%08lx\n", fl_name(fls[i]), (unsigned long)hr);
      if (SUCCEEDED(hr) && d) {
         dev = d;
         ctx = c;
         dev_fl = got;
         got_fl = fl_name(got);
         step_ok();
         break;
      }
      printf("[%10.3f ms] %-34s      (rejected)\n", now_ms(), "");
   }
   if (!g_agedevict) {
      count(dev != NULL, "device_created");
   } else if (!dev) {
      DXGI_QUERY_VIDEO_MEMORY_INFO mem = {0};
      ++g_fail;
      aged_failure("parent_device", hr, 0, 0, AGED_DIM, DXGI_FORMAT_B8G8R8A8_UNORM, &mem);
   }

   if (dev) {
      if (g_agedevict) {
         g_step = "agedevict";
         run_aged(dev, ctx, sel_ad, &descs[sel].AdapterLuid);
      } else if (g_share) {
         run_share(dev, ctx, &descs[sel].AdapterLuid); /* 不进缺省套；给了 -share 仅运行这两项 */
      } else if (g_sharex) {
         run_sharex(dev, ctx, &descs[sel].AdapterLuid, dev_fl); /* 不进缺省套；给了 -sharex 仅运行扩展共享组 */
      } else if (g_displayable) {
         run_displayable(dev, &descs[sel].AdapterLuid); /* 不进缺省套；给了 -displayable 仅运行可显示组 */
      } else if (g_rotate) {
         run_rotate(sel_ad); /* 不进缺省套；自建 BGRA + VIDEO 设备，运行三条无窗口合成交换链 */
      } else if (g_window) {
         run_window(dev, ctx); /* -window 先运行 Blt 模型窗口交换链三项（不进缺省套） */
         if (g_win_removed) {
            /* -winhang 之后设备已被移除，在它上面建 flip 交换链没有意义 */
            printf("NOTE: device removed after -winhang; win_flip_seq / win_flip_disc SKIP\n");
            count_skip("win_flip_seq");
            count_skip("win_flip_disc");
         } else {
            run_window_flip(dev, ctx, DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, "win_flip_seq"); /* 再运行 flip 模型两项 */
            run_window_flip(dev, ctx, DXGI_SWAP_EFFECT_FLIP_DISCARD, "win_flip_disc");
         }
      } else if (g_donotwait) {
         run_donotwait(dev, ctx); /* -donotwait 仅运行 Map DO_NOT_WAIT 一项 */
      } else if (g_d2dtext) {
         run_d2dtext(sel_ad, dev, ctx); /* -d2dtext 仅运行 D2D / DirectWrite 文字链各项 */
      } else if (g_fl101) {
         run_fl101(sel_ad); /* -fl101 仅运行 FL 10_1 的十项（自建 {10_1} 设备） */
      } else if (g_dcomp) {
         run_dcomp(sel_ad); /* -dcomp 三类交换链（自建 BGRA 设备） */
      } else if (g_gs) {
         run_gs(dev, ctx); /* -gs 几何着色器各项（主设备） */
      } else if (g_so) {
         run_so(dev, ctx); /* -so 不带 GS 的流输出（主设备） */
      } else if (g_query) {
         run_query(dev, ctx); /* -query 查询与谓词各项（主设备） */
      } else if (g_offer) {
         run_offer(dev, ctx); /* -offer DXGI 让出 / 收回探针（主设备，FL 10_1） */
      } else if (g_presentcaps) {
         run_presentcaps(dev, ctx); /* -presentcaps 零拷贝能力探针（主设备） */
      } else if (g_d3d111) {
         run_d3d111(dev, ctx); /* -d3d111 D3D11.1 接口探针（主设备） */
      } else if (g_dflip) {
         run_dflip(dev, ctx); /* -dflip 主显示器翻页模型窗口 + 三段帧数 */
      } else if (g_hwfq) {
         run_hwfq(dev, ctx); /* -hwfq 排队翻页、显示间隔与段 3 的取消 */
         if (g_hwfq_cancel) {
            run_hwfq_cancel(dev, ctx); /* -cancel 呈现管理器排远期帧再主动取消 */
         }
      } else if (g_vrr) {
         run_vrr(dev, ctx); /* -vrr 带撕裂许可的直接翻转，四档帧率 */
      } else if (g_pdur) {
         run_pdur(dev, ctx); /* -pdur 呈现时长的查询与设置 */
      } else if (g_oneframe) {
         run_oneframe(dev, ctx); /* -oneframe 三幅各仅交一帧，300 ms 后屏上取点 */
      } else if (g_hdr10) {
         run_hdr10(dev, ctx); /* -hdr10 盖满显示器的 10 位 HDR10 静止画面 */
      } else if (g_mpo) {
         run_mpo(dev, ctx); /* -mpo 叠加平面窗口 + 移动段与静止段 */
      } else if (g_mpoyuv) {
         run_mpoyuv(dev, ctx); /* -mpoyuv YUV 合成交换链 + 移动段与静止段 */
      } else if (g_dswap) {
         run_dswap(dev, ctx); /* -dswap 解码交换链 + 逐层呈现 */
      } else if (g_longwin) {
         /* 长时窗口；内部移除设备后按同一适配器与特性级别重建，更新 dev / ctx */
         run_longwin(dev_fl, &dev, &ctx);
      } else if (g_fsfront) {
         run_fsfront(dev, ctx); /* 独占全屏一帧 + 前缓冲读回 */
      } else if (g_wsicaps) {
         run_wsicaps(dev, ctx); /* 五段取证，见文件头的模式说明 */
      } else if (g_stereo) {
         run_stereo(sel_ad, dev, ctx, &descs[sel].AdapterLuid); /* 立体开放情况探针 */
      } else {
         count(run_clear_readback(dev, ctx), "clear_readback");
         run_draw_tests(dev, ctx); /* 5 个绘制与拷贝判据项 */
         if (g_hang) {
            run_hang(adapters[sel], &dev, &ctx); /* 内部释放旧 dev/ctx 并置 NULL */
         }
      }
      if (ctx) {
         ctx->lpVtbl->Release(ctx);
      }
      if (dev) {
         dev->lpVtbl->Release(dev);
      }
   }

   for (int i = 0; i < n_adapters; i++) {
      adapters[i]->lpVtbl->Release(adapters[i]);
   }
   factory->lpVtbl->Release(factory);

   if (g_fail) {
      exit_code = EXIT_FAIL;
   }
   result(exit_code, got_fl);
   return exit_code;
}
