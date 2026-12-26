/*
 * gpu-win/mesa/tests/d3d9probe/d3d9probe.c：D3D9 探针
 *
 * SPDX-License-Identifier: MIT
 * Copyright (c) 2026 Meari
 *
 * 文档：D9-TEST-PROBE
 *
 * 用途：不改驱动的现状记录与 PC 自检。上板时记录 D3D9 运行时在新显示路径上的现状
 * （CreateDeviceEx(HAL) 的返回码、进程里装了哪些模块），并以各子命令读回的画面检查 D3D9 的
 * 能力面；PC 上用 -warp 路的 D3D9On12 + D3D12 WARP 自检探针自身的逻辑。
 *
 * 子命令一览（用法与判据见下面的"流程"）：
 *   -clear：可见窗口清红、Present、GetRenderTargetData 读回比对；
 *   -tri：四组着色器画三角形并读回内外两点；
 *   -ff：固定功能三角形四相（光照、雾、两级纹理阶段）读回；
 *   -ff2：多灯光、镜面、顶点雾与表雾、纹理坐标变换八相读回；
 *   -states：Alpha 测试、用户裁剪面、点精灵、sRGB 写入与十七项扩展相各一幅读回；
 *   -tex：DXT1/3/5 采样、渲染到纹理再采样、立方体与体纹理采样、StretchRect 各一幅读回；
 *   -const：整数常量循环、布尔常量分支、流频率实例化、用户内存顶点绘制、多流六相读回；
 *   -query：事件完成、已知三角形的遮挡计数、时间戳递增与频率；
 *   -share：D3D9Ex 共享纹理跨进程与 D3D11 双向打开；
 *   -fs：全屏独占、换模式、最小化还原后 Reset 与重建、Gamma；
 *   -fsreset：窗口建设备后 Reset 到全屏，复现 TrackMania 的切全屏路径；
 *   -fsgame：同一路径换成 TrackMania 的建设备参数，Reset 后按游戏主循环连续呈现 10 秒；
 *   -fsblack：-fsgame 的建设备参数，每帧先画进 1920x1080 渲染目标纹理再画到后备缓冲并 Present，
 *     逐帧判呈现源、前缓冲（GetFrontBufferData）与屏上是不是黑帧，另读内核的 DISP_STATE 光圈
 *     字段（见 fb_loop 前的说明）；
 *   -usermem：以程序内存为存储的 SYSTEMMEM 平面表面与纹理，写入后经 GPU 读回程序内存逐像素比对，
 *     不出画面；
 *   -reclaim：先建 DirectDraw 设备，再在普通 D3D9 设备上反复建放 1920x1080 渲染目标纹理与
 *     512x512 托管纹理，走 BO 缓存的让出与收回和提交前的分页栅栏等待，复现 TrackMania 第二帧的
 *     路径（见 run_reclaim 前的说明）；
 *   -mpo：9_3 与 11_x 两个 D3D11 设备的叠加能力、叠加格式核对与呈现时长逐项对照，另建一个
 *     D3D9Ex 设备后销毁；不显示窗口、不交帧（见 run_mpo 前的说明）；
 *   -ropt：9_3 D3D11 设备的 UpdateSubresource（整面与带框的纹理、带框的缓冲）与 DiscardResource，
 *     参照侧是同等级的 WARP 设备；另在 D3D9Ex 设备上记录单色卷积核与一位格式的返回码；不显示
 *     窗口、不交帧（见 run_ropt 前的说明）。
 *
 * 流程（每项打印 TEST ... PASS|FAIL|SKIP，末行 RESULT，d3d11probe 同款风格）：
 *   1. 拿 IDirect3D9Ex。四种拿法（互斥，一次只用一种）：
 *      缺省     Direct3DCreate9Ex(D3D_SDK_VERSION)。判据 runtime。
 *      -9on12   先 D3D12CreateDevice(NULL, FL 11_0)（判据 d3d12_device），再 Direct3DCreate9On12Ex
 *               把这个 D3D12 设备交给 D3D9On12（判据 runtime）。板上没有 D3D12 用户态驱动时，
 *               D3D12CreateDevice 失败的返回码就是要记录的现状。
 *      -warp    先 IDXGIFactory4::EnumWarpAdapter（判据 warp_adapter），D3D12CreateDevice 建在
 *               Microsoft Basic Render Driver 上（判据 d3d12_device），再 Direct3DCreate9On12Ex
 *               （判据 runtime）。这条路不需要任何 GPU 厂商驱动，是电脑上运行通探针自身逻辑的自检模式。
 *               经 D3D9On12 而不直接让 D3D9 用 WARP 的原因：dxgkrnl 给软件适配器（0x1414:0x008c）的
 *               DX9 用户态驱动名确实是 d3d10warp.dll（它也真导出 D3D9 的 OpenAdapter），但 d3d9.dll
 *               枚举适配器时不列软件适配器（电脑上实测 Direct3DCreate9Ex 只列硬件适配器），程序又
 *               没有选适配器的接口，唯一入口是应用兼容性数据库的 ForceWARP 行为；探针不改系统
 *               兼容性设置。因此电脑上的"WARP 路"走 D3D9On12 + D3D12 WARP。
 *      -wpftier 不建 D3D9 对象，只经 Windows PowerShell 读 WPF 的渲染层级（见第 4 步）。
 *   1a. 选适配器（pick_adapter）：缺省模式取驱动名含 rk3588gpu_umd 的适配器，没有时取厂商号不是
 *      0x1414（微软软件适配器）的第一个，都没有才用 0 号；-9on12/-warp 用 0 号。打一行
 *      "  d3d9: using adapter[N] of M driver=… reason=…"。下面各子命令都在这个适配器上建设备，
 *      "running on adapter N only" 与 adapter[N] 行写的就是它。板上 D3D9 可能把 Microsoft Basic
 *      Display 的输出列成 0 号适配器（驱动 d3d10warp.dll），在它上面建的设备整个运行在 WARP 上。
 *   2. 逐个适配器打（适配器判据是全部适配器的与；-clear 不打 create_hal，建设备由第 3 步做）：
 *      adapter_ident  GetAdapterIdentifier：驱动名、描述、厂商号、设备号。
 *      caps_hal       GetDeviceCaps(D3DDEVTYPE_HAL)，成功时带 VertexShaderVersion / PixelShaderVersion。
 *      create_hal     CreateDeviceEx(D3DDEVTYPE_HAL)：窗口模式、隐藏焦点窗口（本程序不出画面），
 *                     成功就立刻 Release。返回码逐适配器打印，作为板上的现状记录。
 *   3. -clear（可与 -warp/-9on12 同用，D3D9 对象的拿法同第 1 步）：256x256 可见窗口
 *      （会话 1），Clear 成红色、Present、GetRenderTargetData 读回逐像素比对。判据：
 *      clear_window   可见窗口建成且 CreateDeviceEx(HAL) 成功。交换效果用 COPY（Present 之后后备缓冲
 *                     内容保留，读回才有定义；DISCARD 不保证）；窗口类背景刷就是红色，窗口一出现
 *                     就是红，没有先白后红的闪变。
 *      clear_present  BeginScene / Clear(红) / EndScene / Present 都成功，各步返回码逐个打印。
 *      clear_red      GetRenderTargetData 拷到系统内存表面，逐像素比对全红；失败打首个坏像素与取值。
 *      Present 后保持约 2 秒再读回再退出，窗口至少显示 1 秒（防闪烁规则）；Linkr 截图在这 2 秒里做。
 *   4. -tri（可与 -warp/-9on12 同用）：256x256 可见窗口（会话 1），固定深灰底，
 *      四组着色器各画一次同一位置的三角形（vs_1_1/ps_1_4 绿、vs_2_0/ps_2_0 蓝、vs_3_0/ps_3_0 黄，
 *      第 4 组 vs_3_0/ps_3_0 经 TANGENT1、BINORMAL1、DEPTH1、TEXCOORD8 四个 varying 配对，白），
 *      每组 Present 后保持约 1.1 秒，GetRenderTargetData 读回三角形内外各一点比对：
 *      tri_tokens      手写 ps_1_4 字节码的令牌流逐字段核对（fxc 10.0.26100 已不收 ps_1_x，见下面的数组注）。
 *      tri_decl        顶点声明（一个 FLOAT4 POSITION 元素）与八份着色器对象都建成。
 *      tri_window      可见窗口建成且 CreateDeviceEx(HAL) 成功（COPY 交换效果，读回才有定义）。
 *      tri_draw1..4    BeginScene/Clear/SetVertexDeclaration/SetVertexShader/SetPixelShader/SetRenderState
 *                      (CULLMODE)/DrawPrimitiveUP/EndScene/Present 都成功，九个返回码逐个打印；
 *                      四组颜色不同，读回值能对上组；第 4 组只有四个 varying 全部按用途与下标
 *                      配对时才读回白，任何一项错配至少一个通道为 0。
 *      tri_scr_in1..4  Present 后约 300 ms、DwmFlush 之后，从整屏 DC 取三角形中心 (128,145)，
 *                      应是本组颜色（±4）。读的是屏上像素，判帧有没有真的上屏。
 *      tri_scr_bg1..4  同一时刻取客户区左上角内 (8,8)，应是深灰底（±4）。窗口置顶并固定在 (64,64)，
 *                      不被控制台盖住（同 d3d11probe -window）。
 *      tri_read1..4    三角形内一点 (128,145) 是本组颜色、外一点 (24,40) 是深灰底；失败打两个取值。
 *      另打三种记录行，不进本程序的 TEST 与 RESULT：窗口显示之后、建设备与第一帧 Present 之前一行
 *      tri_screen_pre:（2.17 起），整屏 DC 取客户区角点 (8,8)，对上类画刷的深灰（±4）写 live=1、对不上写
 *      live=0，判桌面合成在不在工作，开发板判据拿它作 -tri 这一步的前提（live=0 时判 INVALID，不把 DWM
 *      没在合成误判成呈现回归）；
 *      建好设备后一行 tri_display:（活动路径数、主显示器与窗口所在显示器的有效 DPI、
 *      主显示器的物理与逻辑尺寸、窗口 DPI；本程序不设 DPI 感知，缩放不是 100% 时屏上取点会落偏）；每幅保持结束、
 *      读回之前再取一次屏上两点，打 tri_late[n]:，verdict 为 on-time / late（300 ms 没上屏、保持末尾上了）/
 *      never-prev（整段保持仍是上一幅）/ never / lost，用来分开"晚到"与"这一帧始终没上屏"。
 *   5. -ff（可与 -warp/-9on12 同用）：256x256 可见窗口（会话 1），固定深灰底，
 *      不给任何着色器，用固定功能（FVF 顶点 + 纹理阶段状态 + 渲染状态）画同一位置的三角形四幅，
 *      每幅 Present 后保持约 1.1 秒并读回三角形内外各一点。四相各只开被测的一项（互不叠加，
 *      雾全开时读回只能是雾色，叠加会让后面的相读不出自己的结果）：
 *      ff base   纯固定功能：光照关，纹理阶段 0 取顶点色（SELECTARG1/DIFFUSE），读回绿。
 *      ff light  开一盏白色平行光（Direction=(0,0,1)，顶点法线 (0,0,-1)，N·L=1），读回顶点色（青）。
 *      ff fog    开线性雾（start=0.4、end=0.49，顶点 z=0.5 >= end，雾因子夹为 0），读回纯雾色（蓝）。
 *      ff tex    开两级纹理阶段（0: MODULATE(TEXTURE,DIFFUSE)，1: MODULATE(TEXTURE,CURRENT)），
 *                tex0=(255,128,0)、tex1=(255,255,0)，顶点色白，读回乘积（橙）。
 *      另打一行 ff_umdlog: 扫本进程自己的 UMD 用户态日志（C:\rock5t\tmp\d3d10umd-<pid>.log，UMD 是
 *      进程内 DLL，只看本进程那一段）里的 "$FF"——运行时把固定功能转成带 $FF 注释的着色器时，
 *      收方（我们的 UMD）才看得到字节码，探针只能经用户态日志判它；同一行的 umd_devices= 是本进程
 *      在本驱动上建的设备数，为 0 时着色器根本没交到本驱动。电脑 -warp 路没有本项目的 UMD，此行
 *      如实打 "not found"。这行是记录不是判据。
 *   6. -states（可与 -warp/-9on12 同用）：256x256 可见窗口（会话 1），固定深灰底，
 *      不给着色器，Alpha 测试、用户裁剪面、点精灵、sRGB 写入各画一幅静止画面，每幅 Present 后保持
 *      约 1.1 秒并读回比对。四相各只开被测的一项（四个开关每相显式设全，互不叠加）：
 *      st alpha   顶点 Alpha 从三角形顶点 255 渐变到底边 0（RGB 全绿），ALPHAFUNC=GREATEREQUAL、
 *                 ALPHAREF=128：内点 (128,100) 插值 Alpha 约 196 保留读回绿，内点 (128,170) 约 24.5
 *                 被拒读回底色；Alpha 测试不生效时两点同色，读回立刻分不出来。
 *      st clip    用户裁剪面 (1,0,0,0)（单位变换下世界系就是裁剪系，NDC x>=0 保留）：
 *                 内点 (160,165) NDC x=+0.254 读回绿，内点 (96,165) x=-0.246 被裁读回底色。
 *      st point   64x64 像素的点精灵（XYZRHW 顶点，POINTSIZE 即屏幕像素）加 2x2 四色纹理：
 *                 POINTSPRITEENABLE 让纹理坐标横跨整点生成 (0,0)->(1,1)，最近采样下四个象限各取
 *                 一个纹素（红/绿/蓝/品红）；点尺寸不生效则四点全为底色，坐标生成不生效则四点同色。
 *      st srgb    SRGBWRITEENABLE=1：顶点绿通道线性 64/255 经 sRGB 编码写回 137（D3D9 规范曲线
 *                 1.055*x^(1/2.4)-0.055，137.21 两种取整都落 137）；写入不生效时读回 64。
 *                 Clear 不经 sRGB 转换，外点 (24,40) 仍是底色。
 *      另十七相（每相一幅静止画面，Present 后保持约 1.1 秒并读回比对）：
 *      st cull      CULL_CW 下画两组相反绕序的三角形：屏幕上逆时针的标准三角保留（绿），
 *                   顺时针的右移一份被剔掉，露出先铺的蓝底（右点读蓝）。
 *      st fill      线框填充画底边在 y=180.0 的三角形（其余同标准三角形）：内部 (128,145) 是底色，
 *                   底边横线穿过 (128,180) 的像素中心；另打 x=128、176～184 行的诊断列（不判）。
 *      st pointfill 点填充同一三角形：只有三个顶点是绿点，(128,76) 读回绿。
 *      st depthbias 深度测试 LESS：先画红三角（z=0.5 写深度），再以 DEPTHBIAS=-0.25（归一化深度
 *                   单位）画绿三角，绿盖过红；偏移不生效时红留着。没报 D3DPRASTERCAPS_DEPTHBIAS
 *                   时记 SKIP。
 *      st stencil2  TWOSIDEDSTENCILMODE：CW 面 INVERT、CCW 面 KEEP；第一遍不写颜色，第二遍用
 *                   EQUAL 0xFF 重画两个三角形，只有顺时针那一半变绿。
 *      st blend     BLENDOP=SUBTRACT、ONE/ONE，底色 (60,80,0) 上叠 (200,150,0) 读回 (140,70,0)；
 *                   同时开 SEPARATEALPHABLENDENABLE（alpha 因子被错用到 RGB 时结果会变）。
 *      st writemask COLORWRITEENABLE=RED 画 (128,255,255) 三角：红通道 128，绿蓝留底色 64。
 *      st mrt       ps_2_0 同时写 oC0 绿、oC1 蓝；后备缓冲读绿，第 2 个渲染目标读蓝。
 *      st border    U/V=BORDER、边框色黄，三个顶点 UV (1.5,1.5)，读回黄。
 *      st aniso     MINFILTER=ANISOTROPIC、MAXANISOTROPY 取能力上限，4x4 黄纹理缩小采样，读回黄。
 *      st mipbias   256x256 三级纹理（红/绿/蓝）加 MIPMAPLODBIAS=+3，读回 2 级蓝（不生效读 1 级绿）。
 *      st srgbread  SRGBTEXTURE=1 采样 137，线性化后写回 64。
 *      st vertextex vs_3_0 从 D3DVERTEXTEXTURESAMPLER0 取黄色纹素输出到 oD0，读回黄。
 *      st wrap      WRAP0=D3DWRAPCOORD_0：两个三角形（上 XYZRHW 固定功能，下 vs_2_0/ps_2_0）采样
 *                   4x1 红/绿/蓝/黄纹理，左边两个顶点 u=0.8、右顶点 u=0.2；环绕生效时 u 走 0.8 到 1.2，
 *                   左右读点是黄与红（不生效是蓝与绿）。
 *      st usew      ZENABLE=D3DZB_USEW、ZFUNC=LESS：先画近的红三角，再画远的绿三角，读回红
 *                   （深度测试被关掉时读回绿）。D3DZB_USEW 只在设备报 D3DPRASTERCAPS_WBUFFER 时
 *                   有效，没报时记 SKIP（D3D9On12 不报）。
 *      st biasmax   同 depthbias，偏移取 DEPTHBIAS=-1000：D3D9On12 换算成 D3D12 的 DepthBias=INT_MIN。
 *                   偏移后的深度钳制到视口的 MinDepth=0，绿盖过红。红之前先在右侧画一个蓝三角
 *                   作对照，(192,145) 读回蓝；没报 D3DPRASTERCAPS_DEPTHBIAS 时记 SKIP。
 *      st dualsrc   ps_2_0 写 oC0=(40,80,0)/255、oC1=(0.25,0.5,1)，SRCBLEND=ONE、DESTBLEND=SRCCOLOR2，
 *                   中灰 128 的底上读回 (72,144,128)；能力位没有 D3DPBLENDCAPS_SRCCOLOR2 时记 SKIP。
 *                   -9on12 下 Present 回 E_INVALIDARG 时记 SKIP 并写原因：D3D9On12 把 0 号渲染目标的
 *                   混合设置原样抄给 1～7 号（IndependentBlendEnable=TRUE），D3D12 运行时的混合状态
 *                   核对不许 0 号以上的渲染目标在开混合时用 SRC1 系列因子，建管线状态在进驱动之前
 *                   被拒，这不是驱动的回答。
 *      扩展相共用一套资源（st_extobj 判一次）：D24S8（不支持时退 D16）深度模板、4x4 黄与 137
 *      纹理、256x256 三级 mip 纹理、MRT 的第 2 个渲染目标、ps_2_0 与 vs_3_0、顶点声明、
 *      4x1 四色纹理、坐标环绕相的 vs_2_0/ps_2_0、双源混合相的 ps_2_0。
 *      21 相各约 1.1 秒，-states 的缺省看门狗放大到 120 秒。
 *   7. -tex（可与 -warp/-9on12 同用）：256x256 可见窗口（会话 1），固定深灰底，
 *      不给着色器，固定功能采样画七相静止画面，每相 Present 后保持约 1.1 秒并读回内外两点：
 *      dxt1/dxt3/dxt5   4x4 的 DXT1/DXT3/DXT5 压缩纹理（各恰好一块），阶段 0 MODULATE(TEXTURE, DIFFUSE)
 *                       （顶点白）采样画标准三角形，期望红/绿/蓝（565 与 4/8 位 Alpha 分量按位扩展
 *                       都是精确值，无量化差）。
 *      rtt              RENDERTARGET 纹理 Clear 全蓝 + Clear 绿矩形 (96,96)-(192,192) + 画标准三角形，
 *                       换回后备缓冲后把它当纹理采样、画盖满视口的大三角形（UV = 像素/256）：
 *                       内点 UV 落在绿矩形读回绿，外点 UV 落在蓝底读回蓝（与后备缓冲深灰底分得开）。
 *      cube             六面同红的 4x4 立方体纹理，FVF 纹理坐标 3 分量（TEXCOORDSIZE3）全顶点 (0,0,1)，
 *                       方向 +z 选 +Z 面，内点读回红。
 *      vol              4x4x4 各体素同品红的体纹理，纹理坐标全顶点 (0.5,0.5,0.5)，内点读回品红。
 *      stretch          4x4 单色黄纹理的 0 级表面 StretchRect 拉伸到后备缓冲矩形 (64,96)-(192,224)，
 *                       内点在矩形内读回黄，外点在外读回深灰底；源纹理按后备缓冲格式建，无格式转换。
 *      开头打两行 tx: 信息（记录不是判据）：TextureCaps 的立方体/体纹理能力位，加 DXT1/3/5 与
 *      立方体/体纹理格式的 CheckDeviceFormat 返回码；板上 cube/vol 相失败时先看这两行。
 *   8. -ff2（可与 -warp/-9on12 同用）：256x256 可见窗口（会话 1），固定深灰底，八相固定功能画面，
 *      每幅 Present 后保持约 1.1 秒并读回比对。多灯光：方向光（三角形，绿）、点光源与聚光灯（中央
 *      64x64 点精灵，绿）、三盏灯同时开（方向红＋点绿＋聚光蓝，读回白）；镜面相（材质镜面白、Power=8、
 *      方向灯镜面绿，读回绿）；雾：只开顶点雾与只开表雾各一相（线性 start=0.4、end=0.49，读回纯雾色蓝）；
 *      纹理坐标变换相（D3DTS_TEXTURE0 缩放 3 倍、COUNT2，UV (0.25,0.25) 变成 (0.75,0.75)，
 *      2x2 四色纹理取右下角品红）。开头打一行 ff2: 能力记录（最大灯数、雾与纹理变换能力位）。
 *   9. -const（可与 -warp/-9on12 同用）：256x256 可见窗口（会话 1），固定深灰底，六相着色的画面，
 *      每幅 Present 后保持约 1.1 秒并读回比对：整数常量 rep 循环（vs_3_0，i0=4，读回白）、布尔常量
 *      分支（ps_3_0 `if b0`，同一帧左三角绿右三角红）、流频率实例化（两路流＋SetStreamSourceFreq，
 *      DrawIndexedPrimitive 画两个实例，左绿右黄）、用户内存顶点（DrawPrimitiveUP，读回青）、多流
 *      （stream 0 位置、stream 1 颜色，DrawPrimitive，读回黄）、索引的用户内存顶点
 *      （DrawIndexedPrimitiveUP，位置与颜色都在 stream 0，读回黄）。着色器是预编译的 vs_3_0/ps_3_0
 *      字节码，编译命令写在数组上。
 *   10. -wpftier（记录项，与其它模式互斥）：WPF 的渲染层级只有托管属性 RenderCapability.Tier
 *      （PresentationCore），经 Windows PowerShell 读它并打 tier_raw 与 tier（原始值高 16 位）。
 *      判据 wpftier：PowerShell 退出码 0 且解析出层级值。层级本身（0/1/2）是要记录的事实，不判对错。
 *   11. 列进程里的相关模块（-wpftier 之外的所有模式；在所有建设备尝试之后打印，板上据此看
 *      我们的 UMD 有没有被装进进程）：匹配 rk3588gpu_umd*、d3d10warp、d3d9on12 三个名字，
 *      汇总一行 modules:，命中再逐个全路径。
 *   12. -query（可与 -warp/-9on12 同用）：256x256 可见窗口（会话 1），深灰底上画一个绿色
 *      三角形（与 -tri 同一位置的固定功能三角形），Present 后保持约 1.1 秒并读回内外两点。同一帧上
 *      下六个查询：EVENT、两个 OCCLUSION、两个 TIMESTAMP、TIMESTAMPFREQ。判据：
 *      q_queries   六个查询都建成，GetDataSize 与 SDK 布局一致（EVENT/OCCLUSION 4 字节、
 *                  TIMESTAMP/TIMESTAMPFREQ 8 字节）。
 *      q_event     Present 之后轮询 GetData(NULL,0,D3DGETDATA_FLUSH) 到 S_OK（≤5 秒），再读 DWORD。
 *      q_occl      标准三角形（顶点同 -tri）的遮挡计数：面积 5824 像素，容差 ±5%（±291）；
 *                  像素中心采样与边规则让计数略少（电脑上实测 5768）。
 *      q_occl_zero 完全在视口外的第二个三角形，计数必须是 0（仿真成固定值的实现过不了这项）。
 *      q_ts_inc    两个 TIMESTAMP 的取值递增（第二个时间戳的取值大于第一个）。
 *      q_ts_freq   TIMESTAMPFREQ 的取值在 1e3～1e12 之间：查询不完成时 FAIL；取不到合理频率只在
 *                  -9on12/-warp 下 SKIP。这个查询同样要 Issue(END)，没发过时运行时不进驱动、出参不写。
 *      q_read      读回三角形内 (128,145) 绿、外 (24,40) 深灰底，证明遮挡相的画面确实画上了。
 *   13. -share（可与 -warp/-9on12 同用，不出可见画面）：隐藏焦点窗口上建 D3D9Ex 设备，
 *      64x64 A8R8G8B8 共享纹理（D3DUSAGE_RENDERTARGET、D3DPOOL_DEFAULT），用 Clear 四个象限填成
 *      黑、品红、青、蓝四色图样，逐像素读回自校验；再起一个子进程（内部参数 -sharechild <句柄>）按
 *      父进程拿到的共享句柄打开同一张纹理、GetRenderTargetData 逐像素比对；再用 D3D11 打开这张
 *      D3D9Ex 纹理读回，以及反向（D3D11 建 MISC_SHARED、绑定 RENDER_TARGET|SHADER_RESOURCE 的
 *      B8G8R8A8 纹理、画好同样图样，GetSharedHandle 交给 D3D9Ex 打开后读回；另建一张只绑
 *      RENDER_TARGET 的同形纹理交 D3D9Ex 打开：D3D11 设备查到 DisplayableSupported=1 时这一项
 *      计入 pass/fail（判据 sh_rt_only），为 0 或在 -9on12/-warp 下只打一行 "share: record" 记录、
 *      不判，因为这一种要内核驱动声明 DisplayableSupported 才打得开）。第三路是同一块 GPU 上建 D3D12
 *      设备与 D3D11On12 设备，经 D3D11On12 建 MISC_SHARED 纹理、画好同样图样，GetSharedHandle 取到
 *      的旧式句柄交给 D3D9Ex 打开读回（判据 sh_d3d12）：D3D12 用户态驱动建的资源在资源级私有数据里
 *      带共享描述块，D3D9 驱动按描述块还原格式、宽高与级数。第四路至第八路是 FP16 与 sRGB 五项：
 *      D3D11On12 建 64x64 R16G16B16A16_FLOAT 与 R8G8B8A8_UNORM_SRGB 共享纹理各交 D3D9Ex 以
 *      A16B16G16R16F、A8B8G8R8 打开（sh_d12_f16、sh_d12_srgb），D3D11 建同样两张（sh_d11_f16、
 *      sh_d11_srgb），D3D9Ex 自建共享的 A16B16G16R16F 交 D3D11 打开（sh_d9_f16）。五项都按象限的
 *      像素字节原样写、原样读回，逐字节相同为通过；sh_d12_srgb 另在打开的纹理上开 SRGBTEXTURE
 *      采样、开 SRGBWRITEENABLE 写出，读回按 D3D11 功能规范的容差区间比对（三步都过才 PASS）。
 *      D3D9 运行时只放行 DXGI 10、24、28、29、87、88 六种句柄，91、93 两张只打记录行
 *      （share: record sh_d12_srgb dxgi=…）；D3D9 一侧 CheckDeviceFormat 不收该格式时记
 *      SKIP reason=d3d9-format-not-supported。第九路打开不带 RKG_ALLOC_PRIV2 的共享句柄：
 *      D3D11 的 WARP 设备建一张 MISC_SHARED 纹理，它的分配级私有数据由 d3d10warp 写、不是本驱动
 *      的 RKG_ALLOC_PRIV2，把这个句柄交给 D3D9Ex 打开，看缺分配级私有数据时是拒绝（打开 hr 非 0）
 *      还是按“CPU 映射不了”处理（打开成功，D3D10UMD_D3D9_TRACE 的日志里写 basis=no-alloc-priv），
 *      两种各记一行（share: record sh_open_nopriv verdict=<rejected|opened> hr=…），判据只取打开
 *      之后原共享纹理逐象限仍读得回；WARP 设备或共享句柄拿不到时 SKIP，-9on12/-warp 下整条 D3D9
 *      链也在 WARP 上、这一路是普通 WARP 共享，同样 SKIP。判据：sh_window、sh_create、
 *      sh_self、sh_child、sh_d3d11、sh_d3d9、sh_d3d12、sh_d12_f16、sh_d12_srgb、sh_d11_f16、
 *      sh_d11_srgb、sh_d9_f16、sh_open_nopriv；sh_rt_only 只在声明了能力的适配器上计入。D3D11 只经 LoadLibraryA("d3d11.dll") 动态取 D3D11CreateDevice，探针的
 *      链接行不变（D3D11On12CreateDevice 从同一个模块取；D3D12CreateDevice 用已链的 d3d12.lib）。
 *      D3D11 的适配器按 D3D9 适配器标识的厂商号与设备号找，对不上再按描述串找
 *      （不按 D3D9 的适配器 LUID：板上它可能是显示专用适配器的，DXGI 报成 Microsoft Basic Render
 *      Driver）；都找不到时打原因、这三项 SKIP。D3D9On12 的共享句柄不是 D3DKMT 旧式句柄，D3D11 两个
 *      方向都打不开（电脑上实测 0x80070057）：-9on12/-warp 下返回 0x80070057 时这两项打记录行后
 *      SKIP，其它失败照常判 FAIL；缺省路径（板上本驱动）照常判 PASS/FAIL。sh_d3d12 找不到同一块 GPU
 *      的 DXGI 适配器、建不出 D3D12 设备或 D3D11On12 设备时也记 SKIP（x86 进程用不上只注册 ARM64X
 *      的 D3D12 用户态驱动，预期就是这条）。
 *      另打各组的 "share: kmt …-created" 记录行（不判）：在 D3D9 适配器上另建 D3DKMT
 *      设备，对共享句柄查询并打开一次，打出运行时私有数据、资源级与分配私有数据的大小和运行时私有
 *      数据的内容（sh_kmt_dump）。D3D9 运行时打开 D3D11 或 D3D12 建的资源时按运行时私有数据核对字段、不合格
 *      就不调驱动，板上与电脑这几行逐字段对照即可看出差在哪一项。
 *   -mpo（不出可见画面，不交帧）：在 D3D9 选中适配器对应的 DXGI 适配器上建两个 D3D11
 *      设备——被测侧功能等级 9_3（D3D9 驱动接口经 10Level9 层），对照侧 11_1/11_0/10_1（D3D11 一侧的
 *      同名入口）。两边各问：IDXGIOutput2::SupportsOverlays（mpo_support）、IDXGIOutput3::
 *      CheckOverlaySupport 的 B8G8R8A8_UNORM/R8G8B8A8_UNORM/B8G8R8X8_UNORM/NV12（mpo_check）、
 *      64x64 两缓冲合成交换链上的 IDXGISwapChainMedia::CheckPresentDurationSupport，请求 166667、
 *      83333 与 0 微秒（mpo_pdur）；每项以两边的 hr 与取值相同为通过。另在隐藏焦点窗口上按
 *      D3DSWAPEFFECT_FLIPEX 建一个 D3D9Ex 设备、查一次能力后销毁（mpo_d9ex，设备 hr 为 0 即通过）。
 *      两个设备都建不出来时后三项记 SKIP；取不到交换链媒体接口时 mpo_pdur 记 SKIP。合成交换链从不
 *      Present，屏幕上看不到任何内容。
 *   -ropt（不出可见画面，不交帧）：在 D3D9 选中适配器对应的 DXGI 适配器上建一个功能等级 9_3 的 D3D11
 *      设备（被测侧，经 10Level9 层落到 D3D9 驱动接口的 UpdateSubresourceUP 与 Discard），另建一个同等级
 *      的 WARP 设备作参照。两项上传各做一次并逐字节读回：64x64 B8G8R8A8 纹理整面写入行距 256、框
 *      (8,4)-(40,20) 写入 32x16 图样（源数据 3968 字节），4096 字节顶点缓冲的 [1024,3072) 写入 2048
 *      字节；ropt_discard 把渲染目标清成绿、DiscardResource、再清成蓝，读回全蓝。四项都以两侧都与期望
 *      相同为通过；被测侧建不出 9_3 设备时记 SKIP。ropt_conv 只在 D3D9Ex 设备上记录：能力位
 *      CONVOLUTIONMONO、CheckDeviceFormat(D3DFMT_A1)、SetConvolutionMonoKernel 的 1x1 与 7x7、
 *      一位纹理的创建（建成时再调一次 ComposeRects）与 TestCooperativeLevel，只记录、计入 pass。
 *      纹理与缓冲都是离屏资源，焦点窗口从不 ShowWindow，屏幕上看不到任何内容。
 *   14. -fs（板上要预约维护者后运行，电脑上只运行 -h 与 -warp -removed，不进全屏）：WS_POPUP
 *      全屏窗口（类背景刷中灰、DWM cloak 后显示），按当前桌面模式建 HAL 设备进全屏独占（第 1 次切换）：
 *      判据 fs_window；清成中灰、Present、保持 3 秒后读回中心与 (8,8) 两点（fs_present、fs_read1）；
 *      换到 1280×720（第 2 次切换，fs_mode720、fs_read2）再换回（第 3 次切换，fs_modeback、fs_read3）；
 *      最小化再还原模拟失去焦点（记录 TestCooperativeLevel 的返回码），还原后 TestCooperativeLevel
 *      到可 Reset 状态、Reset（第 4 次切换）并重建（fs_reset、fs_rebuild）；Gamma 设一次 0.90
 *      （整屏短暂轻微变暗）再还原，读回斜坡核对（fs_gamma）；释放设备退出全屏（第 5 次切换），
 *      核对桌面模式还原（fs_exit）。全屏期间同一时刻只有一种颜色：中灰（128,128,128），每次切换
 *      间隔至少 3 秒，全程切换 5 次（上限 6），不做逐帧变化（规则见 docs/testing/display-safety.md）。
 *   15. -removed（不出画面）：隐藏焦点窗口建 HAL 设备，另建 64x64 A8R8G8B8 离屏渲染目标、一个
 *      事件查询与一个同尺寸 A8R8G8B8 的系统内存离屏表面；在 -rmwait（缺省 30 秒）窗口里每 200 ms
 *      一次：先对离屏渲染目标 ColorFill，再对事件查询 Issue(END) 并带 D3DGETDATA_FLUSH 轮询
 *      GetData 到完成（单次上限 5 秒），然后查 CheckDeviceState，每次轮询打印一行各返回码。
 *      CheckDeviceState 由运行时处理、不产生 DDI 回调；探针不提交时运行时没有可等的内核调用，
 *      所以先提交再查状态。任一调用首次返回设备已走一类（DEVICEREMOVED/DEVICELOST/
 *      DEVICENOTRESET/DEVICEHUNG/DRIVERINTERNALERROR）时结束等待，打印是哪个调用先报出的与其后的
 *      CheckDeviceState；rm_removed 以 CheckDeviceState 回设备已走一类为通过，只有离屏操作报移除、
 *      CheckDeviceState 仍 S_OK 时判 FAIL 并打印两个值。
 *      随后逐个调用设备入口并打印全部返回码，只判两项：CheckDeviceState（D3D9Ex 的设备状态查询，
 *      返回值含 DEVICEHUNG 与 DEVICEREMOVED）必须回设备已走一类；ColorFill 之后新发一次事件查询、
 *      带 D3DGETDATA_FLUSH 的 GetData 必须失败——运行时认出移除后不再把查询送进驱动，按调用自己
 *      回码，开发板实测整卡复位后查询一族（ColorFill、Issue、GetData、GetRenderTargetData、Reset）
 *      是 D3DERR_INVALIDCALL（0x8876086c，shared/d3d9.h 的 MAKE_D3DHRESULT(2156)），Present 与
 *      CheckDeviceState 是 D3DERR_DEVICEHUNG（0x88760874）；驱动先于运行时知道时，本驱动的门回
 *      D3DDDIERR_DEVICEREMOVED（um/d3dumddi.h 的 MAKE_D3DDDIHRESULT(2160)），运行时折成同值的应用码。
 *      运行时自答的码不经过驱动，"设备已走一类"的要求满足不了；S_OK/S_FALSE 说明查询还报告"能完成"，
 *      与"设备已走后查询永远不会回 S_OK"矛盾，才判 FAIL。TestCooperativeLevel（9Ex 恒 S_OK）、
 *      BeginScene、EndScene、Clear、SetRenderState、CreateTexture、GetRenderTarget 只记录（开发板实测
 *      均为 S_OK）；GetRenderTargetData、Present、Reset 也只记录。判定项不满足时记 FAIL，输出调用名
 *      与返回码。
 *      进程不崩、不挂起。离屏渲染目标、事件查询或系统内存表面创建失败时输出一行 ERROR（对象与
 *      返回码），等待退化为只查 CheckDeviceState，rm_calls 因缺少判定项记 FAIL。判据 rm_window、
 *      rm_alive、rm_removed、rm_calls；窗口内没有移除时 rm_removed 与 rm_calls 记 SKIP（电脑
 *      -warp 触发不了移除）。
 *   16. -pointclip（不出画面；可与 -9on12/-warp 同用）：隐藏焦点窗口建 HAL 设备，固定功能把两个 32 像素的点精灵
 *      画进 256x256 离屏渲染目标并读回（取值与读点见 run_pointclip 前的说明）：pc_noclip 不开裁剪面，两点都画；
 *      pc_clip 开裁剪面 0 = (1,0,0,0)，整个在保留侧的点照画、整个在裁掉一侧的点不画。判据 pc_window、
 *      pc_create、pc_noclip、pc_clip。
 *
 * 防闪烁：缺省、-9on12、-warp、-wpftier 都不显示窗口（焦点窗口建好从不 ShowWindow），没有任何可见画面；
 *   -share、-mpo、-ropt、-removed、-usermem 与 -pointclip 也不显示窗口。
 *   -clear 是唯一的红色画面：256x256 红色窗口，出现即是红，保持约 2 秒，期间没有别的变化。
 *   -tri 的画面：窗口出现即是深灰（类背景刷；第一幅之前静止至多约 1 秒，其间取角点判桌面合成），之后绿、蓝、
 *   黄、白四个三角形依次各一幅，每幅约 1.1 秒，每秒至多一次换幅，没有红色、没有整屏换色。屏上取点只读像素，
 *   不新增画面；窗口置顶在 (64,64)。
 *   -ff 的画面：同一深灰窗口，绿、青、蓝、橙四个三角形依次各一幅（固定功能，无着色器），每幅约
 *   1.1 秒，每秒至多一次换幅，没有红色、没有整屏换色。
 *   -states 的画面：同一深灰窗口，二十一幅静止画面依次各一幅：上半绿三角形（Alpha 测试保留区）、
 *   右半绿三角形（裁剪面保留区）、中心 64x64 的红/绿/蓝/品红四象限方块（点精灵）、全绿三角形
 *   （sRGB 编码后的绿）、左绿右蓝的两个三角形（剔除）、绿色线框三角形、三个绿点（点填充）、
 *   绿三角形（深度偏移）、右半绿三角形（双面模板）、暗橙三角形（混合）、暗红三角形（写掩码）、
 *   绿三角形（多渲染目标）、黄三角形（边框色）、黄三角形（各向异性）、蓝三角形（mip 偏移）、
 *   暗绿三角形（sRGB 采样）、黄三角形（顶点纹理）、上下两个左黄右红的小三角形（坐标环绕）、
 *   红三角形（W 缓冲取值）、灰绿三角形（双源混合）。每幅约 1.1 秒，每秒至多一次换幅；
 *   除点精灵的 64x64 方块与坐标环绕的两个小三角形外都只画屏幕中央的标准三角形，没有整屏换色、
 *   没有红色与其它颜色的交替（含红色的各幅前后都保持约 1.1 秒）。
 *   -tex 的画面：同一深灰窗口，七幅静止画面依次各一幅：红、绿、蓝三个采样三角形（DXT1/3/5）、
 *   蓝底上的绿三角与绿矩形（渲染到纹理的采样结果）、红三角形（立方体纹理）、品红三角形（体纹理）、
 *   深灰底上的黄色矩形（StretchRect）。每幅约 1.1 秒，每秒至多一次换幅，没有整屏换色。
 *   -ff2 的画面：同一深灰窗口，八幅静止画面依次各一幅：绿三角形（方向光）、中央 64x64 纯绿方块
 *   （点光源与聚光灯）、纯白方块（三盏灯相加）、纯绿方块（镜面）、蓝三角形（顶点雾与表雾各一幅）、
 *   品红三角形（纹理坐标变换）。每幅约 1.1 秒，每秒至多一次换幅；方块边长 64 像素，符合防闪烁规则。
 *   -const 的画面：同一深灰窗口，六幅静止画面依次各一幅：白三角形（整数常量循环）、左绿右红两个三角形
 *   （布尔常量分支）、左绿右黄两个三角形（流频率实例化）、青三角形（用户内存顶点）、黄三角形（多流）、
 *   黄三角形（索引的用户内存顶点）。每幅约 1.1 秒，每秒至多一次换幅，没有整屏换色。
 *   -query 的画面：同一深灰窗口，深灰底上一个绿色三角形一幅（与 -tri 的第一幅同位置），保持约
 *   1.1 秒后隐藏，期间没有换幅、没有整屏换色。
 *   -fs 的画面：全屏独占，同一时刻只有一种颜色：中灰（128,128,128），窗口出现时就是中灰（类背景刷，
 *   显示前 DWM cloak），期间没有第二种颜色、没有逐帧变化。显示模式切换 5 次（进全屏、换 1280×720、
 *   换回、最小化还原后的 Reset、退出），每次间隔至少 3 秒；最小化后桌面露出至少 3 秒；
 *   Gamma 设一次 0.90（整屏短暂轻微变暗）再还原，两次之间 3 秒。全程不超过 6 次切换。
 *   -reclaim 的画面：256x256 深灰窗口，第 0 帧只有深灰；之后每一帧都相同：左边一个 64x64 绿方块、右边一个
 *   64x64 蓝方块，最后一帧保持约 1.1 秒。全程只有方块出现这一次变化，没有整屏换色。
 *   -fsblack 的画面：全程只有一种颜色——深灰（32,32,32）。窗口出现时就是深灰（类背景刷），Reset 到全屏后
 *   每帧把渲染目标纹理清成同一深灰、再整屏拷到后备缓冲，帧与帧完全相同。驱动或系统仍有交替黑帧时，屏上
 *   在深灰与黑之间切换，两者相对亮度差约 1.4%，低于 WCAG 2.3.1 的闪烁门槛（10%）；不用亮色、不交替换色。
 *
 * 结果行：RESULT pass=<p> fail=<f> exit=<码> mode=<default|9on12|warp|mpo|ropt|wpftier|fsblack|fsgame|fsreset> adapters=<n>。
 *   前置判据不通过时，依赖它的项打 SKIP（不计 pass / fail）。
 *   退出码：0 = 全对；1 = 判据有 FAIL；4 = TIMEOUT（-t 看门狗）；10 = abort()；64 = 用法错误；
 *           0xC0000005 等 = 崩溃（CRASH 段）。
 *
 * 用法：d3d9probe [-clear] [-tri] [-ff] [-ff2] [-states] [-tex] [-const] [-query] [-share] [-mpo] [-ropt] [-fs]
 *                 [-removed] [-usermem] [-pointclip] [-reclaim] [-9on12] [-warp] [-wpftier] [-t <超时 ms>]
 *                 [-rmwait <ms>] [-h]
 *   -9on12 与 -warp 互斥；-warp 隐含 -9on12 的拿法（都要先有 D3D12 设备）；-clear、-tri、-ff、-ff2、-states、
 *   -tex、-const、-query、-share、-removed 都可与 -9on12/-warp 同用，这些模式互斥；-mpo、-ropt 与 -fs 也与
 *   -9on12/-warp 互斥（电脑上只运行 -h）；-wpftier 与其它模式互斥。
 * 编译：mesa/tests/build-tests.ps1 -Arch arm64|x64|x86（三个架构都编；clang-cl /W4 /WX，
 *       链 dxgi.lib d3d9.lib d3d12.lib user32.lib，见 build-tests.ps1；-share 的 D3D11 侧
 *       运行时 LoadLibraryA("d3d11.dll")，不链导入库）。
 * 板上：wddm 变体装好后会话 1 直接运行缺省、-9on12 与 -wpftier，记 stdout 原文。
 *   会话 1 运行 -clear，判据是 clear_red 读回全红，Linkr 截到红色窗口。会话 1 运行 -tri、-ff 与 -states，
 *   判据是各相 tri_read / ff_read / st_read 读回，只记结果与日志；-ff 另以 ff_umdlog 行与用户态日志
 *   原文记运行时给没给 $FF 着色器。会话 1 运行 -tex，只记结果与日志：七相 tx_read 按类别归类
 *   （DXT 采样、渲染到纹理、立方体、体纹理、StretchRect），失败相把各点取值与开头的两行 tx:
 *   信息（能力位与格式查询）一并收回，判是资源路径还是采样路径的问题。
 *   -query、-share 在板上缺省路径运行：查询走本驱动的 gallium 查询与栅栏，共享走
 *   D3D9Ex 的 KMT 共享句柄与 pfnOpenResource；-9on12 下 -share 的 D3D11 两项只记返回码并 SKIP。
 *   -removed 在板上缺省路径运行：先起探针，再由外部触发一次 GPU 引擎复位；
 *   探针等待期间每次轮询先提交一次离屏操作（对离屏渲染目标 ColorFill，事件查询到完成），再查
 *   CheckDeviceState，等到位后逐项记移除后各入口的返回码，只判 CheckDeviceState 与带
 *   D3DGETDATA_FLUSH 的 GetData。
 *   -fs 要预约维护者：ARM64 版进出全屏、换 1280×720 再换回、最小化还原后
 *   Reset 与重建、Gamma 设与还原，判 RESULT fail=0 且两个口回到原模式。
 *   电脑：mesa\tests\out\x64\d3d9probe.exe -warp（RESULT fail=0）；
 *   -clear、-tri、-ff、-states、-tex 用 -warp 运行（mesa\tests\out\x64\d3d9probe.exe -warp -clear、
 *   -warp -tri、-warp -ff、-warp -states、-warp -tex，RESULT fail=0）；另运行 -warp -query 与
 *   -warp -share（共享的 D3D11 两项 SKIP，fail=0）；-fs 在电脑上只运行 -h，不进全屏（全屏要上板），
 *   -removed 运行 -warp（移除两项 SKIP，fail=0）。
 */
#include <windows.h>
#include "probe_umd_id.h"
#include <winternl.h> /* NTSTATUS：d3dkmthk.h 要用 */
#include <d3dkmthk.h> /* -share 的共享句柄诊断：D3DKMT 查询与打开资源的结构（函数经 GetProcAddress 取） */
#include <initguid.h>
#include <dxgi.h>
#include <dxgi1_4.h> /* -warp：IDXGIFactory4::EnumWarpAdapter（Win10 起有） */
#include <d3d9.h>
#include <ddraw.h>    /* -reclaim：先建 DirectDraw 设备（DirectDrawCreateEx 运行时从 ddraw.dll 取，不链导入库） */
#include <d3d9on12.h> /* Direct3DCreate9On12Ex 与 D3D9ON12_ARGS（WDDM 3.2 起系统组件） */
#include <d3d12.h>    /* -9on12 / -warp 都要先有 D3D12 设备 */
#include <d3d11.h>    /* -share：D3D11 打开共享纹理（D3D11CreateDevice 运行时从 d3d11.dll 取） */
#include <d3d11_1.h>  /* -ropt：ID3D11DeviceContext1::DiscardResource（丢弃资源） */
#include <psapi.h>    /* K32EnumProcessModules（kernel32 导出） */

#include <ctype.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../driver/rk3588gpu_wddm.h" /* -fsblack：Escape 信封与 0xE03 DISP_STATE 的出参结构 */

#define PROBE_VERSION "2.17 (tri compositor premise)"

enum {
   EXIT_PASS = 0,
   EXIT_FAIL = 1,
   EXIT_TIMEOUT = 4,
   EXIT_ABORT = 10,
   EXIT_USAGE = 64,
};

/* -tri 的画面取值：底色深灰，四组各一色（绿、蓝、黄、白），读回比对忽略 Alpha 位。
   三角形顶点放在像素 (72,180)、(184,180)、(128,76) 的中心；读回点取三角形内 (128,145) 与
   外 (24,40)，离每条边都还有约 34 像素，半像素级的光栅化约定差到不了这两个点。 */
#define TRI_BG 0x00404040ul          /* 深灰底：Clear 用 D3DCOLOR_XRGB 的同值，读回期望值按字节拼好 */
#define TRI_IN_X 128
#define TRI_IN_Y 145
#define TRI_OUT_X 24
#define TRI_OUT_Y 40
#define TRI_HOLD_MS 1100             /* 每幅画面的保持时长，防闪烁规则要求至少 1 秒 */
/* -tri 的屏上取点：Present 之后约 300 ms、DwmFlush 之后，从整屏 DC 取三角形中心
   (128,145) 与客户区左上角内 (8,8) 两点。三角形中心应是本组颜色，角上应是深灰底；读的是 DWM
   合成之后屏上的像素，不是后备缓冲，所以能判出帧有没有上屏（GetRenderTargetData 读回判不出）。
   容差 ±4 同 d3d11probe -window 的屏上取点。 */
#define TRI_SCREEN_MS 300
#define TRI_CORNER_X 8
#define TRI_CORNER_Y 8
#define TRI_SCREEN_TOL 4
/* -tri 首帧之前的角点取样（tri_screen_pre）：每 50 ms 泵一次消息、DwmFlush 三次再取，对上深灰即停，最多等 1 秒。
   窗口出现时系统可能放一段显示动画，动画里角点是窗口与背后内容的混合色，所以不只取一次。 */
#define TRI_PRE_STEP_MS 50
#define TRI_PRE_MS 1000

static const char *volatile g_step = "startup";
static uint32_t g_timeout_ms = 20000;
static int g_timeout_given; /* -t 给过：-states 的缺省超时不再放大 */
static int g_9on12;   /* -9on12：Direct3DCreate9On12Ex，D3D12 设备建在缺省适配器上 */
static int g_warp;    /* -warp：同 -9on12，但 D3D12 设备建在 Microsoft Basic Render Driver 上 */
static int g_clear;   /* -clear：可见窗口清红、Present、GetRenderTargetData 读回比对 */
static int g_tri;     /* -tri：四组着色器画三角形、各组读回内外各一点 */
static int g_ff;      /* -ff：固定功能三角形四相（光照、雾、两级纹理阶段）、各相读回 */
static int g_ff2;     /* -ff2：多灯光、镜面、顶点雾与表雾、纹理坐标变换八相、各相读回 */
static int g_states;  /* -states：Alpha 测试、用户裁剪面、点精灵、sRGB 写入与十七项扩展相各一帧读回 */
static int g_tex;     /* -tex：DXT1/3/5、渲染到纹理、立方体与体纹理、StretchRect 各一帧读回 */
static int g_const;   /* -const：整数常量循环、布尔常量分支、实例化、用户内存顶点与多流六相 */
static int g_query;   /* -query：事件、遮挡、时间戳与频率 */
static int g_share;   /* -share：D3D9Ex 共享纹理跨进程与 D3D11 双向打开 */
static int g_mpo;     /* -mpo：9_3 与 11_x 两个 D3D11 设备的叠加能力、核对与呈现时长，不显示窗口、不交帧 */
static int g_ropt;    /* -ropt：9_3 设备的整面与带框上传、丢弃，以及 D3D9Ex 的单色卷积核与一位格式 */
static int g_fs;      /* -fs：全屏独占、换模式、最小化还原后 Reset 与重建、Gamma */
static int g_fsreset; /* -fsreset：窗口建设备后 Reset 到全屏，复现 TrackMania 的切全屏路径 */
static int g_fsgame;  /* -fsgame：-fsreset 换成 TrackMania 的建设备参数，Reset 后按游戏主循环连续呈现 10 秒 */
static int g_fsblack; /* -fsblack：-fsgame 的建设备参数，每帧先画进渲染目标纹理再拷到后备缓冲，逐帧判黑帧 */
static int g_removed; /* -removed：设备移除后各调用的返回码，不出画面 */
static int g_usermem; /* -usermem：用户内存平面表面与纹理写入后经 GPU 读回程序内存，不出画面 */
static int g_pointclip; /* -pointclip：点精灵加用户裁剪面，画进离屏渲染目标后读回，不出画面 */
static int g_reclaim; /* -reclaim：先建 DirectDraw 设备，再在 D3D9 设备上反复建放大块纹理（BO 缓存的让出与收回） */
static uint32_t g_rmwait_ms = 30000; /* -rmwait：-removed 等设备移除的窗口，缺省 30 秒 */
static unsigned long long g_sharechild_handle; /* 内部参数 -sharechild <句柄十六进制>：父进程起的子进程角色 */
static int g_wpftier; /* -wpftier：只经 PowerShell 读 WPF 渲染层级，不建 D3D9 对象 */
/* 各子命令建设备、问能力用的 D3D9 适配器序号，由 pick_adapter 选（见那里的注释） */
static UINT g_adapter;
static int g_pass, g_fail;
static const char *g_mode_name = "default";

/* ---- 崩溃 / abort / 超时取证（d3d11probe 同款的最小版） ------------------------------------------------- */
static LONG WINAPI
crash_filter(EXCEPTION_POINTERS *ep)
{
   fflush(stdout);
   fprintf(stderr, "\nCRASH: exception 0x%08lx during step '%s'\nRESULT pass=? fail=? exit=crash mode=%s adapters=?\n",
           (unsigned long)ep->ExceptionRecord->ExceptionCode, g_step, g_mode_name);
   fflush(stderr);
   return EXCEPTION_EXECUTE_HANDLER;
}

static void
on_abort(int sig)
{
   (void)sig;
   fflush(stdout);
   fprintf(stderr, "\nABORT: abort() during step '%s'\nRESULT pass=? fail=? exit=%d mode=%s adapters=?\n",
           g_step, EXIT_ABORT, g_mode_name);
   fflush(stderr);
   _exit(EXIT_ABORT);
}

static DWORD WINAPI
watchdog(LPVOID p)
{
   (void)p;
   Sleep(g_timeout_ms);
   fflush(stdout);
   fprintf(stderr, "\nTIMEOUT: no result after %lu ms (stuck in step '%s'?)\nRESULT pass=? fail=? exit=%d mode=%s adapters=?\n",
           (unsigned long)g_timeout_ms, g_step, EXIT_TIMEOUT, g_mode_name);
   fflush(stderr);
   /* 主线程可能停在 UMD 里，不做清理退出（d3d11probe 同款） */
   TerminateProcess(GetCurrentProcess(), EXIT_TIMEOUT);
   return 0;
}

/* ---- 判据计数 ------------------------------------------------------------------------------------------ */
static void
test_result(int ok, const char *name)
{
   if (ok) {
      ++g_pass;
      printf("TEST %-13s PASS\n", name);
   } else {
      ++g_fail;
      printf("TEST %-13s FAIL\n", name);
   }
}

/* 带返回码的判据行：失败时把 hr 写在行内（哪个调用、返回什么一眼可查） */
static void
test_hr(int ok, const char *name, HRESULT hr)
{
   if (ok) {
      ++g_pass;
      printf("TEST %-13s PASS hr=0x%08lx\n", name, (unsigned long)hr);
   } else {
      ++g_fail;
      printf("TEST %-13s FAIL hr=0x%08lx\n", name, (unsigned long)hr);
   }
}

/* 前置没过时不运行的项：不算对也不算错 */
static void
test_skip(const char *name)
{
   printf("TEST %-13s SKIP\n", name);
}

/* 前置没过、原因写在同一行的项：reason 与各子命令的 SKIP 记录行同口径 */
static void
test_skip_reason(const char *name, const char *reason)
{
   printf("TEST %-13s SKIP reason=%s\n", name, reason);
}

static void
result(int code, UINT adapters)
{
   probe_umd_report("d3d");
   printf("RESULT pass=%d fail=%d exit=%d mode=%s adapters=%u\n", g_pass, g_fail, code, g_mode_name, adapters);
   /* 末行打完立即冲刷：输出重定向到文件或管道时是全缓冲。电脑上设备建在 NVIDIA 驱动上时，多数
      子命令在进程退出阶段不把缓冲写出（退出码仍是 0），留在缓冲里的后半段输出连同本行一起丢失 */
   fflush(stdout);
}

/* ---- 隐藏焦点窗口（CreateDeviceEx 必须给焦点窗口；不显示，本程序不出画面） ------------------------------ */
static LRESULT CALLBACK
focus_wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
   return DefWindowProcA(w, m, wp, lp);
}

static HWND
make_focus_window(void)
{
   WNDCLASSA wc;
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = focus_wndproc;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.lpszClassName = "gpu-win d3d9probe focus window";
   RegisterClassA(&wc); /* 重复注册失败没有关系：同名类已存在，CreateWindowExA 仍用它 */
   return CreateWindowExA(0, wc.lpszClassName, "d3d9probe", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                          CW_USEDEFAULT, 64, 64, NULL, NULL, wc.hInstance, NULL);
}

/* ---- -clear 的可见窗口：类背景刷就是红色，窗口一出现就是红，没有先白后红的闪变 -------------------------- */
static LRESULT CALLBACK
clear_wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
   return DefWindowProcA(w, m, wp, lp);
}

static HWND
make_clear_window(void)
{
   WNDCLASSA wc;
   RECT r;
   HWND w;
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = clear_wndproc;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.hbrBackground = CreateSolidBrush(RGB(255, 0, 0)); /* 出现即是红，防闪烁规则下唯一的底色 */
   wc.lpszClassName = "gpu-win d3d9probe clear window";
   RegisterClassA(&wc); /* 与前一项相同：重复注册失败没有关系 */
   /* 客户区固定 256x256（Linkr 截图的对象），按它算外框尺寸 */
   r.left = r.top = 0;
   r.right = 256;
   r.bottom = 256;
   AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
   w = CreateWindowExA(0, wc.lpszClassName, "d3d9probe -clear", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                       CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
   if (w) {
      ShowWindow(w, SW_SHOW);
      UpdateWindow(w);
   }
   return w;
}

/* ---- -tri 的可见窗口：类背景刷就是深灰底，窗口一出现就是深灰，没有先白后灰的闪变 --------------------------
 * 窗口用 WS_EX_TOPMOST 并固定在 (64,64)，同 d3d11probe -window。计划任务起的进程拿不到前台，普通窗口会被
 * 控制台或别的窗口盖住，屏上取点就取到别人的像素。画面内容不变。 */
static HWND
make_tri_window(void)
{
   WNDCLASSA wc;
   RECT r;
   HWND w;
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = clear_wndproc;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.hbrBackground = CreateSolidBrush(RGB(64, 64, 64)); /* 出现即是深灰，与每幅画面的 Clear 底色一致 */
   wc.lpszClassName = "gpu-win d3d9probe tri window";
   RegisterClassA(&wc); /* 重复注册失败没有关系：同名类已存在，CreateWindowExA 仍用它 */
   /* 客户区固定 256x256（Linkr 截图的对象），按它算外框尺寸 */
   r.left = r.top = 0;
   r.right = 256;
   r.bottom = 256;
   AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
   w = CreateWindowExA(WS_EX_TOPMOST, wc.lpszClassName, "d3d9probe -tri", WS_OVERLAPPEDWINDOW, 64, 64,
                       r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
   if (w) {
      ShowWindow(w, SW_SHOW);
      UpdateWindow(w);
   }
   return w;
}

/* ---- -ff 的可见窗口：类背景刷就是深灰底，窗口一出现就是深灰，没有先白后灰的闪变 ---------------- */
static HWND
make_ff_window(void)
{
   WNDCLASSA wc;
   RECT r;
   HWND w;
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = clear_wndproc;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.hbrBackground = CreateSolidBrush(RGB(64, 64, 64)); /* 出现即是深灰，与每幅画面的 Clear 底色一致 */
   wc.lpszClassName = "gpu-win d3d9probe ff window";
   RegisterClassA(&wc); /* 重复注册失败没有关系：同名类已存在，CreateWindowExA 仍用它 */
   /* 客户区固定 256x256（Linkr 截图的对象），按它算外框尺寸 */
   r.left = r.top = 0;
   r.right = 256;
   r.bottom = 256;
   AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
   w = CreateWindowExA(0, wc.lpszClassName, "d3d9probe -ff", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                       CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
   if (w) {
      ShowWindow(w, SW_SHOW);
      UpdateWindow(w);
   }
   return w;
}

/* ---- -states 的可见窗口：类背景刷就是深灰底，窗口一出现就是深灰，没有先白后灰的闪变 ------------ */
static HWND
make_states_window(void)
{
   WNDCLASSA wc;
   RECT r;
   HWND w;
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = clear_wndproc;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.hbrBackground = CreateSolidBrush(RGB(64, 64, 64)); /* 出现即是深灰，与每幅画面的 Clear 底色一致 */
   wc.lpszClassName = "gpu-win d3d9probe states window";
   RegisterClassA(&wc); /* 重复注册失败没有关系：同名类已存在，CreateWindowExA 仍用它 */
   /* 客户区固定 256x256（Linkr 截图的对象），按它算外框尺寸 */
   r.left = r.top = 0;
   r.right = 256;
   r.bottom = 256;
   AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
   w = CreateWindowExA(0, wc.lpszClassName, "d3d9probe -states", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                       CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
   if (w) {
      ShowWindow(w, SW_SHOW);
      UpdateWindow(w);
   }
   return w;
}

/* ---- -ff2 / -const / -query 的可见窗口：类背景刷就是深灰底，窗口一出现就是深灰 -----------
 * 三个模式同款：客户区 256x256，标题区分模式，类名由调用方给（窗口类名不能重复注册成不同背景刷）。 */
static HWND
make_probe_window(const char *cls, const char *title)
{
   WNDCLASSA wc;
   RECT r;
   HWND w;
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = clear_wndproc;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.hbrBackground = CreateSolidBrush(RGB(64, 64, 64)); /* 出现即是深灰，与每幅画面的 Clear 底色一致 */
   wc.lpszClassName = cls;
   RegisterClassA(&wc); /* 重复注册失败没有关系：同名类已存在，CreateWindowExA 仍用它 */
   /* 客户区固定 256x256（Linkr 截图的对象），按它算外框尺寸 */
   r.left = r.top = 0;
   r.right = 256;
   r.bottom = 256;
   AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
   w = CreateWindowExA(0, wc.lpszClassName, title, WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                       r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
   if (w) {
      ShowWindow(w, SW_SHOW);
      UpdateWindow(w);
   }
   return w;
}

/* ---- 屏上取点（做法同 d3d11probe -window）：等 DWM 把交上来的帧合成到屏上，再从整屏 DC 取色 -------- */
/* DwmFlush 几次；dwmapi 动态取，不改链接库。取不到就只睡一会儿。 */
static void
dwm_settle(void)
{
   static HRESULT(WINAPI * flush)(void);
   static int tried;
   if (!tried) {
      HMODULE m = LoadLibraryA("dwmapi.dll");
      tried = 1;
      if (m)
         flush = (HRESULT(WINAPI *)(void))(void *)(uintptr_t)GetProcAddress(m, "DwmFlush");
   }
   for (int i = 0; i < 3; i++) {
      if (flush)
         flush();
      else
         Sleep(16);
   }
}

/* 客户区 (cx,cy) 在屏上的颜色：整屏 DC 是 DWM 合成之后的结果。GetDC(hwnd) 读的是窗口自己的 GDI 位图，
   交上来的帧不一定在里面，所以不用它判。失败回 CLR_INVALID；sx、sy 写回屏幕坐标。 */
static COLORREF
screen_px(HWND hwnd, int cx, int cy, LONG *sx, LONG *sy)
{
   POINT p;
   COLORREF c;
   HDC sdc;
   p.x = cx;
   p.y = cy;
   ClientToScreen(hwnd, &p);
   *sx = p.x;
   *sy = p.y;
   sdc = GetDC(NULL);
   if (sdc == NULL)
      return CLR_INVALID;
   c = GetPixel(sdc, p.x, p.y);
   ReleaseDC(NULL, sdc);
   return c;
}

/* want 按探针读回期望值的拼法给：0x00RRGGBB */
static int
screen_px_near(COLORREF c, unsigned long want, int tol)
{
   if (c == CLR_INVALID)
      return 0;
   return abs((int)GetRValue(c) - (int)((want >> 16) & 0xFF)) <= tol &&
          abs((int)GetGValue(c) - (int)((want >> 8) & 0xFF)) <= tol &&
          abs((int)GetBValue(c) - (int)(want & 0xFF)) <= tol;
}

/* 屏上取色写成 "r,g,b"，取不到写 "invalid" */
static const char *
screen_px_str(COLORREF c, char *buf, size_t n)
{
   if (c == CLR_INVALID)
      snprintf(buf, n, "invalid");
   else
      snprintf(buf, n, "%u,%u,%u", GetRValue(c), GetGValue(c), GetBValue(c));
   return buf;
}

/* -tri 的显示环境一行（只记录，不进判据）：活动路径数（QueryDisplayConfig 的 QDC_ONLY_ACTIVE_PATHS，扩展双屏是 2）、
   主显示器的物理与逻辑尺寸和有效 DPI、窗口所在显示器的有效 DPI、窗口自己的 DPI。本程序不设 DPI 感知（d3d11probe
   -window 自 1.60 起设），窗口按 96 DPI 由 DWM 缩放，取点按逻辑坐标：缩放不是 100% 时屏上取点会落到客户区别处，
   这一行用来把这种情况与上屏滞后分开。不感知的线程问显示器 DPI 一律得 96，所以问之前把本线程临时切到
   per-monitor V2（SetThreadDpiAwarenessContext，Win10 1607 起），问完切回；切不了时物理尺寸与 DPI 记 0。
   DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2 = (HANDLE)-4 [SDK: shared/windef.h]；MDT_EFFECTIVE_DPI = 0
   [SDK: um/shellscalingapi.h]。三个接口都按名字取，不改链接库。 */
static void
tri_display_line(HWND w)
{
   typedef HANDLE(WINAPI * PFN_SETTHREADDPICTX)(HANDLE);
   typedef UINT(WINAPI * PFN_GETDPIFORWINDOW)(HWND);
   typedef HRESULT(WINAPI * PFN_GETDPIFORMONITOR)(HMONITOR, int, UINT *, UINT *);
   HMODULE u = GetModuleHandleA("user32.dll");
   HMODULE sh = LoadLibraryA("shcore.dll");
   PFN_SETTHREADDPICTX set_ctx =
      u ? (PFN_SETTHREADDPICTX)(void *)(uintptr_t)GetProcAddress(u, "SetThreadDpiAwarenessContext") : NULL;
   PFN_GETDPIFORWINDOW dpi_win = u ? (PFN_GETDPIFORWINDOW)(void *)(uintptr_t)GetProcAddress(u, "GetDpiForWindow") : NULL;
   PFN_GETDPIFORMONITOR dpi_mon =
      sh ? (PFN_GETDPIFORMONITOR)(void *)(uintptr_t)GetProcAddress(sh, "GetDpiForMonitor") : NULL;
   const POINT origin = { 0, 0 };
   HMONITOR prim = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
   HMONITOR wmon = MonitorFromWindow(w, MONITOR_DEFAULTTONEAREST);
   MONITORINFO lmi, pmi;
   UINT pdpi = 0, wdpi = 0, dy = 0;
   long paths = -1;
   LONG qrc;
   UINT32 np = 0, nm = 0;

   /* 活动路径数：先取缓冲大小，再真的查一次（大小只是上限） */
   qrc = GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm);
   if (qrc == ERROR_SUCCESS) {
      DISPLAYCONFIG_PATH_INFO *pa = (DISPLAYCONFIG_PATH_INFO *)calloc(np ? np : 1, sizeof(*pa));
      DISPLAYCONFIG_MODE_INFO *ma = (DISPLAYCONFIG_MODE_INFO *)calloc(nm ? nm : 1, sizeof(*ma));
      if (pa != NULL && ma != NULL) {
         qrc = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, pa, &nm, ma, NULL);
         if (qrc == ERROR_SUCCESS)
            paths = (long)np;
      }
      free(pa);
      free(ma);
   }

   /* 逻辑尺寸：本线程不感知 DPI 时 GetMonitorInfo 给的就是缩放后的 */
   memset(&lmi, 0, sizeof(lmi));
   lmi.cbSize = sizeof(lmi);
   GetMonitorInfoA(prim, &lmi);
   memset(&pmi, 0, sizeof(pmi));
   pmi.cbSize = sizeof(pmi);
   {
      HANDLE old = set_ctx != NULL ? set_ctx((HANDLE)(intptr_t)-4) : NULL;
      if (old != NULL) {
         GetMonitorInfoA(prim, &pmi);
         if (dpi_mon != NULL) {
            if (FAILED(dpi_mon(prim, 0, &pdpi, &dy)))
               pdpi = 0;
            if (FAILED(dpi_mon(wmon, 0, &wdpi, &dy)))
               wdpi = 0;
         }
         set_ctx(old);
      }
   }
   printf("  tri_display: active_paths=%ld primary_dpi=%u primary_px=%ldx%ld primary_logical=%ldx%ld "
          "window_monitor_dpi=%u window_monitor=%s window_dpi=%u (qdc=%ld; record only, not judged)\n",
          paths, pdpi, (long)(pmi.rcMonitor.right - pmi.rcMonitor.left), (long)(pmi.rcMonitor.bottom - pmi.rcMonitor.top),
          (long)(lmi.rcMonitor.right - lmi.rcMonitor.left), (long)(lmi.rcMonitor.bottom - lmi.rcMonitor.top), wdpi,
          wmon == prim ? "primary" : "other", dpi_win != NULL ? (unsigned)dpi_win(w) : 0u, (long)qrc);
   if (sh != NULL)
      FreeLibrary(sh);
}

/* 保持期间照常泵消息，窗口才不会被系统标成未响应；到时返回 */
static void
pump_for_ms(DWORD ms)
{
   DWORD start = GetTickCount();
   for (;;) {
      MSG m;
      while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
         TranslateMessage(&m);
         DispatchMessageA(&m);
      }
      if (GetTickCount() - start >= ms)
         return;
      Sleep(10);
   }
}

/* ---- 进程模块列表：板上要看我们的 UMD 与系统组件有没有被装进进程 -------------------------------- */
static int
path_has(const char *path, const char *needle)
{
   char low[MAX_PATH];
   size_t i;
   if (strlen(path) >= sizeof(low))
      return 0;
   for (i = 0; path[i]; i++)
      low[i] = (char)tolower((unsigned char)path[i]);
   low[i] = 0;
   return strstr(low, needle) != NULL;
}

static void
list_modules(void)
{
   HMODULE mods[1024];
   DWORD need = 0;
   int have_umd = 0, have_warp = 0, have_9on12 = 0;
   g_step = "modules";
   if (!EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &need)) {
      printf("modules: enumerate failed gle=%lu\n", (unsigned long)GetLastError());
      return;
   }
   DWORD cnt = need / sizeof(HMODULE);
   if (cnt > 1024)
      cnt = 1024;
   for (DWORD i = 0; i < cnt; i++) {
      char name[MAX_PATH];
      if (!GetModuleFileNameA(mods[i], name, sizeof(name)))
         continue;
      if (path_has(name, "rk3588gpu_umd")) {
         have_umd = 1;
         printf("  module: %s\n", name);
      } else if (path_has(name, "d3d10warp")) {
         have_warp = 1;
         printf("  module: %s\n", name);
      } else if (path_has(name, "d3d9on12")) {
         have_9on12 = 1;
         printf("  module: %s\n", name);
      }
   }
   printf("modules: rk3588gpu_umd=%s d3d10warp=%s d3d9on12=%s\n", have_umd ? "loaded" : "absent",
          have_warp ? "loaded" : "absent", have_9on12 ? "loaded" : "absent");
}

/* ---- 选 D3D9 适配器 ------------------------------------------------------------------------------------
 * 板上 D3D9 可能把 Microsoft Basic Display 的输出列成 0 号适配器：它的驱动是 d3d10warp.dll、厂商号 0x1414，
 * 建在它上面的设备整个运行在 WARP 上，本驱动只被问能力、不建设备，测不到本驱动。缺省模式按适配器标识选：
 *   1. 驱动名含 rk3588gpu_umd 的第一个适配器（本 GPU）；
 *   2. 没有时取厂商号不是 0x1414（微软的软件适配器）的第一个（电脑上的独立显卡）；
 *   3. 都没有才用 0 号。
 * -9on12/-warp 的适配器由 D3D9On12 按 D3D12 设备交出，照用 0 号。选中的序号与原因打一行，各子命令的
 * "running on adapter N only" 与 adapter[N] 行用同一个序号。 */
#define ADAPTER_VENDOR_MICROSOFT 0x1414u

static void
pick_adapter(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   UINT i;
   int umd = -1, hw = -1;
   const char *why = "only-adapter";
   D3DADAPTER_IDENTIFIER9 id;

   g_adapter = 0;
   if (g_9on12) {
      why = "9on12";
   } else if (n > 1) {
      for (i = 0; i < n; i++) {
         memset(&id, 0, sizeof(id));
         if (FAILED(d9->lpVtbl->GetAdapterIdentifier(d9, i, 0, &id)))
            continue;
         if (umd < 0 && path_has(id.Driver, "rk3588gpu_umd"))
            umd = (int)i;
         if (hw < 0 && id.VendorId != ADAPTER_VENDOR_MICROSOFT)
            hw = (int)i;
      }
      if (umd >= 0) {
         g_adapter = (UINT)umd;
         why = "driver-rk3588gpu_umd";
      } else if (hw >= 0) {
         g_adapter = (UINT)hw;
         why = "first-non-microsoft-vendor";
      } else {
         why = "no-hardware-adapter-adapter-0";
      }
   } else if (n == 0) {
      why = "no-adapter";
   }

   memset(&id, 0, sizeof(id));
   if (n > 0 && SUCCEEDED(d9->lpVtbl->GetAdapterIdentifier(d9, g_adapter, 0, &id)))
      printf("  d3d9: using adapter[%u] of %u driver=\"%s\" desc=\"%s\" vendor=0x%04lx device=0x%04lx reason=%s\n",
             g_adapter, n, id.Driver, id.Description, (unsigned long)id.VendorId, (unsigned long)id.DeviceId,
             why);
   else
      printf("  d3d9: using adapter[%u] of %u reason=%s\n", g_adapter, n, why);
}

/* ---- -wpftier：经 Windows PowerShell 读 WPF 的 RenderCapability.Tier ------------ */
static void
run_wpftier(void)
{
   g_step = "wpftier";
   /* WPF 的渲染层级只有托管属性 RenderCapability.Tier（PresentationCore），拿它的公开入口就是托管运行时；
      经 Windows PowerShell 读，原始值的高 16 位是层级（0/1/2）。 */
   const char *ps = "Add-Type -AssemblyName PresentationCore; "
                    "$t=[int][System.Windows.Media.RenderCapability]::Tier; "
                    "Write-Output ('raw=0x{0:x8} tier={1}' -f $t, ($t -shr 16))";
   char cmd[512];
   char out[2048];
   int n = snprintf(cmd, sizeof(cmd), "powershell.exe -NoProfile -NonInteractive -Command \"%s\"", ps);
   if (n <= 0 || (size_t)n >= sizeof(cmd)) {
      ++g_fail;
      printf("TEST wpftier      FAIL (command build failed)\n");
      result(EXIT_FAIL, 0);
      return;
   }
   FILE *f = _popen(cmd, "r"); /* 捕获 stdout；PowerShell 的报错走本进程的 stderr，照常可见 */
   if (!f) {
      ++g_fail;
      printf("TEST wpftier      FAIL (_popen failed)\n");
      result(EXIT_FAIL, 0);
      return;
   }
   size_t got = fread(out, 1, sizeof(out) - 1, f);
   int cst = _pclose(f);
   out[got] = 0;
   const char *r = strstr(out, "raw=0x");
   unsigned long raw = r ? strtoul(r + 6, NULL, 16) : 0;
   int ok = (cst == 0 && r != NULL);
   printf("  wpftier: powershell exit=%d tier_raw=0x%08lx tier=%lu\n", cst, raw, raw >> 16);
   /* 层级本身（0/1/2）是要记录的事实，判据只是"取到了" */
   if (ok) {
      ++g_pass;
      printf("TEST wpftier      PASS\n");
   } else {
      ++g_fail;
      printf("TEST wpftier      FAIL (powershell exit=%d, tier not parsed)\n", cst);
   }
   result(ok ? EXIT_PASS : EXIT_FAIL, 0);
}

/* ---- -clear：清红、Present、GetRenderTargetData 读回比对 ------------ */
static void
run_clear(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   int ident_ok = 1, caps_ok = 1;
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DSurface9 *rt = NULL, *mem = NULL;
   HRESULT hr = E_FAIL;

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   for (UINT i = 0; i < n; i++) {
      /* 适配器现状照旧逐个打；-clear 只在 pick_adapter 选的那个适配器上运行 */
      D3DADAPTER_IDENTIFIER9 id;
      memset(&id, 0, sizeof(id));
      g_step = "adapter_ident";
      hr = d9->lpVtbl->GetAdapterIdentifier(d9, i, 0, &id);
      printf("  adapter[%u]: GetAdapterIdentifier hr=0x%08lx driver=\"%s\" desc=\"%s\" vendor=0x%04lx device=0x%04lx\n",
             i, (unsigned long)hr, SUCCEEDED(hr) ? id.Driver : "?", SUCCEEDED(hr) ? id.Description : "?",
             (unsigned long)id.VendorId, (unsigned long)id.DeviceId);
      if (FAILED(hr))
         ident_ok = 0;

      D3DCAPS9 caps;
      memset(&caps, 0, sizeof(caps));
      g_step = "caps_hal";
      hr = d9->lpVtbl->GetDeviceCaps(d9, i, D3DDEVTYPE_HAL, &caps);
      printf("  adapter[%u]: GetDeviceCaps(HAL)  hr=0x%08lx", i, (unsigned long)hr);
      if (SUCCEEDED(hr))
         printf(" vs=0x%08lx ps=0x%08lx", (unsigned long)caps.VertexShaderVersion,
                (unsigned long)caps.PixelShaderVersion);
      printf("\n");
      if (FAILED(hr))
         caps_ok = 0;
   }
   test_result(ident_ok, "adapter_ident");
   test_result(caps_ok, "caps_hal");
   if (n == 0) {
      test_skip("clear_window");
      test_skip("clear_present");
      test_skip("clear_red");
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  clear: %u adapters, running on adapter %u only\n", n, g_adapter);

   g_step = "clear_window";
   w = make_clear_window();
   if (!w) {
      printf("ERROR: CreateWindowExA for the visible window failed gle=%lu\n", (unsigned long)GetLastError());
   } else {
      D3DPRESENT_PARAMETERS pp;
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      /* COPY：Present 之后后备缓冲内容保留，GetRenderTargetData 读回才有定义（DISCARD 不保证） */
      pp.SwapEffect = D3DSWAPEFFECT_COPY;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_UNKNOWN; /* 窗口模式跟桌面格式 */
      pp.hDeviceWindow = w;
      hr = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev);
      printf("  adapter[%u]: CreateDeviceEx(HAL, copy, visible) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr, (void *)dev);
   }
   test_hr(SUCCEEDED(hr) && dev, "clear_window", hr);
   if (!dev) {
      if (w) {
         ShowWindow(w, SW_HIDE);
         DestroyWindow(w);
      }
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   g_step = "clear_present";
   {
      HRESULT h1 = dev->lpVtbl->BeginScene(dev);
      HRESULT h2 = SUCCEEDED(h1) ? dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(255, 0, 0), 1.0f, 0)
                                 : h1;
      HRESULT h3 = SUCCEEDED(h2) ? dev->lpVtbl->EndScene(dev) : h2;
      HRESULT h4 = SUCCEEDED(h3) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : h3;
      printf("  clear: BeginScene/Clear/EndScene/Present hr=0x%08lx/0x%08lx/0x%08lx/0x%08lx color=0x00ff0000\n",
             (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4);
      test_hr(SUCCEEDED(h4), "clear_present", h4);
   }

   /* 窗口至少显示 1 秒（防闪烁规则）；Linkr 截图在这约 2 秒里做，之后才读回 */
   g_step = "clear_hold";
   pump_for_ms(2000);

   g_step = "clear_red";
   {
      D3DSURFACE_DESC rtd;
      memset(&rtd, 0, sizeof(rtd));
      HRESULT h1 = dev->lpVtbl->GetRenderTarget(dev, 0, &rt);
      if (SUCCEEDED(h1))
         h1 = rt->lpVtbl->GetDesc(rt, &rtd);
      HRESULT h2 = SUCCEEDED(h1)
                       ? dev->lpVtbl->CreateOffscreenPlainSurface(dev, rtd.Width, rtd.Height, rtd.Format,
                                                                  D3DPOOL_SYSTEMMEM, &mem, NULL)
                       : h1;
      HRESULT h3 = SUCCEEDED(h2) ? dev->lpVtbl->GetRenderTargetData(dev, rt, mem) : h2;
      int match = 0;
      long badx = -1, bady = -1;
      unsigned long got = 0;
      if (SUCCEEDED(h3)) {
         if (rtd.Format != D3DFMT_X8R8G8B8 && rtd.Format != D3DFMT_A8R8G8B8) {
            printf("ERROR: -clear readback: backbuffer format 0x%08lx is neither X8R8G8B8 nor A8R8G8B8, "
                   "pixel compare unsupported\n",
                   (unsigned long)rtd.Format);
         } else {
            D3DLOCKED_RECT lr;
            HRESULT h4 = mem->lpVtbl->LockRect(mem, &lr, NULL, D3DLOCK_READONLY);
            if (SUCCEEDED(h4)) {
               match = 1;
               for (UINT y = 0; y < rtd.Height && match; y++) {
                  const unsigned char *row = (const unsigned char *)lr.pBits + (size_t)y * (size_t)lr.Pitch;
                  for (UINT x = 0; x < rtd.Width; x++) {
                     const unsigned char *px = row + (size_t)x * 4;
                     /* X8R8G8B8/A8R8G8B8 小端内存字节序是 B,G,R,X；按字节拼，X/Alpha 位不查 */
                     unsigned long v = (unsigned long)px[0] | ((unsigned long)px[1] << 8) |
                                       ((unsigned long)px[2] << 16) | ((unsigned long)px[3] << 24);
                     if ((v & 0x00fffffful) != 0x00ff0000ul) {
                        match = 0;
                        badx = (long)x;
                        bady = (long)y;
                        got = v;
                        break;
                     }
                  }
               }
               mem->lpVtbl->UnlockRect(mem);
            } else {
               h3 = h4;
            }
         }
      }
      printf("  clear_red: %lux%lu format=0x%08lx match=%s", (unsigned long)rtd.Width, (unsigned long)rtd.Height,
             (unsigned long)rtd.Format, match ? "yes" : "no");
      if (!match) {
         if (badx >= 0)
            printf(" first_bad=(%ld,%ld) got=0x%08lx want=0x00ff0000", badx, bady, got);
         else
            printf(" readback_hr=0x%08lx", (unsigned long)h3); /* API 失败：返回码写在这一行 */
      }
      printf("\n");
      test_result(match, "clear_red");
   }

   /* 先隐藏再释放设备，窗口不会在销毁瞬间闪回别的颜色（d3d11probe 同款顺序） */
   ShowWindow(w, SW_HIDE);
   if (rt)
      rt->lpVtbl->Release(rt);
   if (mem)
      mem->lpVtbl->Release(mem);
   dev->lpVtbl->Release(dev);
   DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -tri 的着色器字节码 ------------------------------------------------------------------------
 * 源与编译命令（能用 fxc 预编译的预编译成数组，命令在源码旁注明）：
 *   顶点着色器源（同一份，按档各编一次）：
 *     float4 VSMain(float4 pos : POSITION) : SV_Position { return pos; }
 *     fxc /nologo /T vs_1_1 /E VSMain /Fh vs_1_1_vs.h tri_shaders.hlsl
 *     fxc /nologo /T vs_2_0 /E VSMain /Fh vs_2_0_vs.h tri_shaders.hlsl
 *     fxc /nologo /T vs_3_0 /E VSMain /Fh vs_3_0_vs.h tri_shaders.hlsl
 *   像素着色器源（每色一份，fxc 会把常量折进 def 令牌与 swizzle，读回值不受影响）：
 *     float4 PSMain() : COLOR0 { return float4(<r>, <g>, <b>, 1); }
 *     fxc /nologo /T ps_2_0 /E PSMain /Fh ps_2_0_blue.h   ps_blue.hlsl    （float4(0,0,1,1)）
 *     fxc /nologo /T ps_3_0 /E PSMain /Fh ps_3_0_yellow.h ps_yellow.hlsl  （float4(1,1,0,1)）
 *   ps_1_4：fxc 10.0.26100 回 X3539（ps_1_x 已移除），本机 d3dcompiler_40/41/42/47 的 D3DCompile
 *   都回 E_NOTIMPL（0x80004001），没有可用的机器编译器。按 D3D9 令牌格式手写，
 *   令牌流逐字段核对在 check_ps14_tokens（tri_tokens 判据，每次 -tri 都运行）。
 *
 * 令牌格式依据（SDK shared/d3d9types.h 与本机实测）：
 *   版本令牌：像素着色器高 16 位 0xFFFF（顶点 0xFFFE），8-15 位大版本、0-7 位小版本，ps_1_4 = 0xFFFF0104。
 *   指令令牌：0-15 位操作码；SM1 不写长度字段（写 0，指令长度由型号固定），SM2+ 的长度在 24-27 位。
 *   参数令牌：31 位恒为 1（参数令牌的标记；这一位为 0 时被当指令令牌解析，手写时最容易漏）。
 *   参数令牌其余位：0-10 位寄存器号；写掩码 16-19 位（全写 0xF）；swizzle 16-23 位（0xE4 = 不改写）；
 *   寄存器类型：28-30 位是低 3 位、11-12 位是高 2 位（D3DSP_REGTYPE_SHIFT=28 / SHIFT2=8）。
 *   ps_1_4 的输出寄存器就是 r0（TEMP，类型 0，目的令牌 0x800F0000），与 ps_2_0 起的 oC0（COLOROUT，
 *   类型 8，目的令牌 0x800F0800）不同。
 */
static const DWORD g_tri_vs11[] = { /* vs_1_1：dcl_position v0; mov oPos, v0（fxc 产出，CTAB 注释照原样） */
   0xFFFE0101, 0x0014FFFE, 0x42415443, 0x0000001C, 0x00000023, 0xFFFE0101,
   0x00000000, 0x00000000, 0x00000100, 0x0000001C, 0x315F7376, 0x4D00315F,
   0x6F726369, 0x74666F73, 0x29522820, 0x534C4820, 0x6853204C, 0x72656461,
   0x6D6F4320, 0x656C6970, 0x30312072, 0xAB00312E, 0x0000001F, 0x80000000,
   0x900F0000, 0x00000001, 0xC00F0000, 0x90E40000, 0x0000FFFF,
};
static const DWORD g_tri_vs20[] = { /* vs_2_0：同一源 */
   0xFFFE0200, 0x0014FFFE, 0x42415443, 0x0000001C, 0x00000023, 0xFFFE0200,
   0x00000000, 0x00000000, 0x00000100, 0x0000001C, 0x325F7376, 0x4D00305F,
   0x6F726369, 0x74666F73, 0x29522820, 0x534C4820, 0x6853204C, 0x72656461,
   0x6D6F4320, 0x656C6970, 0x30312072, 0xAB00312E, 0x0200001F, 0x80000000,
   0x900F0000, 0x02000001, 0xC00F0000, 0x90E40000, 0x0000FFFF,
};
static const DWORD g_tri_vs30[] = { /* vs_3_0：dcl 同时声明输入 v0 与输出 oPos */
   0xFFFE0300, 0x0014FFFE, 0x42415443, 0x0000001C, 0x00000023, 0xFFFE0300,
   0x00000000, 0x00000000, 0x00000100, 0x0000001C, 0x335F7376, 0x4D00305F,
   0x6F726369, 0x74666F73, 0x29522820, 0x534C4820, 0x6853204C, 0x72656461,
   0x6D6F4320, 0x656C6970, 0x30312072, 0xAB00312E, 0x0200001F, 0x80000000,
   0x900F0000, 0x0200001F, 0x80000000, 0xE00F0000, 0x02000001, 0xE00F0000,
   0x90E40000, 0x0000FFFF,
};
/* 手写 ps_1_4（绿）：def c0, 0, 1, 0, 1; mov r0, c0。令牌核对在 check_ps14_tokens。 */
static const DWORD g_tri_ps14[] = {
   0xFFFF0104, /* 版本 ps_1_4 */
   0x00000051, /* DEF（SM1 指令令牌不带长度） */
   0xA00F0000, /* 目的 c0：31 位置 1、寄存器 0、类型 CONST（28-30 位 = 2）、写掩码全开 */
   0x00000000, /* def x = 0.0f（绿） */
   0x3F800000, /* def y = 1.0f */
   0x00000000, /* def z = 0.0f */
   0x3F800000, /* def w = 1.0f */
   0x00000001, /* MOV */
   0x800F0000, /* 目的 r0：31 位置 1、寄存器 0、类型 TEMP（0）、写掩码全开；ps_1_4 的输出寄存器就是 r0 */
   0xA0E40000, /* 源 c0：类型 CONST、swizzle 0xE4 不改写、无修饰 */
   0x0000FFFF, /* END */
};
static const DWORD g_tri_ps20[] = { /* ps_2_0（蓝）：def c0, 0, 0, 1, 1; mov oC0, c0 */
   0xFFFF0200, 0x0014FFFE, 0x42415443, 0x0000001C, 0x00000023, 0xFFFF0200,
   0x00000000, 0x00000000, 0x00000100, 0x0000001C, 0x325F7370, 0x4D00305F,
   0x6F726369, 0x74666F73, 0x29522820, 0x534C4820, 0x6853204C, 0x72656461,
   0x6D6F4320, 0x656C6970, 0x30312072, 0xAB00312E, 0x05000051, 0xA00F0000,
   0x00000000, 0x00000000, 0x3F800000, 0x3F800000, 0x02000001, 0x800F0800,
   0xA0E40000, 0x0000FFFF,
};
static const DWORD g_tri_ps30[] = { /* ps_3_0（黄）：def (1,0,0,0) 加 swizzle 0x10 = (1,1,0,1)，fxc 折叠 */
   0xFFFF0300, 0x0014FFFE, 0x42415443, 0x0000001C, 0x00000023, 0xFFFF0300,
   0x00000000, 0x00000000, 0x00000100, 0x0000001C, 0x335F7370, 0x4D00305F,
   0x6F726369, 0x74666F73, 0x29522820, 0x534C4820, 0x6853204C, 0x72656461,
   0x6D6F4320, 0x656C6970, 0x30312072, 0xAB00312E, 0x05000051, 0xA00F0000,
   0x3F800000, 0x00000000, 0x00000000, 0x00000000, 0x02000001, 0x800F0800,
   0xA0100000, 0x0000FFFF,
};

/* 第 4 组：vs_3_0/ps_3_0 之间经四个"用途、下标"配对的 varying。驱动按 nine 的式子把 TANGENT1、
 * BINORMAL1、DEPTH1 换成 GENERIC 32、33、35（超出 tgsi_to_nir 的 32 个 GENERIC 槽），TEXCOORD8 换成
 * GENERIC 8（与 COLOR1 的保留槽重叠），四项都要按像素着色器的输入换到紧凑槽；顶点着色器按同一张表取槽。
 * 两侧寄存器号故意不同（顶点 o1～o4 依次是 TEXCOORD8、DEPTH1、BINORMAL1、TANGENT1，像素 v0～v3 依次是
 * TANGENT1、BINORMAL1、DEPTH1、TEXCOORD8），D3D9 只按用途与下标配对（D3DDECLUSAGE，shared/d3d9types.h）。
 * 取值：顶点着色器给 TANGENT1 = (1,0,0,0)、BINORMAL1 = (0,1,0,0)、DEPTH1 = (0,0,1,0)、
 * TEXCOORD8 = (0,0,0,1)。像素着色器算 s = 四项之和、m = saturate(2 × (t.x, b.y, d.z, c.w) − s)，输出
 * (m.xyz × m.w, 1)。四项全部配对正确时 m = (1,1,1,1)，读回白；任意两项互换、某项读到 0 或读到
 * 全 1 的缺省值时，至少一个通道为 0。全部取值是 0 与 1，插值与量化都是精确值。
 * 源与编译命令（Windows SDK 10.0.26100 的 fxc）：
 *   顶点：struct VO { float4 pos : POSITION; float4 c8 : TEXCOORD8; float4 d1 : DEPTH1;
 *                     float4 b1 : BINORMAL1; float4 t1 : TANGENT1; };
 *         VO VSMain(float4 pos : POSITION) { VO o; o.pos = pos; o.c8 = float4(0,0,0,1);
 *           o.d1 = float4(0,0,1,0); o.b1 = float4(0,1,0,0); o.t1 = float4(1,0,0,0); return o; }
 *         fxc /nologo /T vs_3_0 /E VSMain /Fh vary_vs.h vary_vs.hlsl
 *   像素：float4 PSMain(float4 t1 : TANGENT1, float4 b1 : BINORMAL1, float4 d1 : DEPTH1,
 *                       float4 c8 : TEXCOORD8) : COLOR0 { float4 s = t1 + b1 + d1 + c8;
 *           float4 m = saturate(2 * float4(t1.x, b1.y, d1.z, c8.w) - s); return float4(m.xyz * m.w, 1); }
 *         fxc /nologo /T ps_3_0 /E PSMain /Fh vary_ps.h vary_ps.hlsl
 * fxc 的汇编：顶点 dcl_texcoord8 o1、dcl_depth1 o2、dcl_binormal1 o3、dcl_tangent1 o4；
 * 像素 dcl_tangent1 v0、dcl_binormal1 v1、dcl_depth1 v2、dcl_texcoord8 v3。 */
static const DWORD g_tri_vs30_vary[] = {
   0xFFFE0300, 0x0014FFFE, 0x42415443, 0x0000001C, 0x00000023, 0xFFFE0300,
   0x00000000, 0x00000000, 0x00000100, 0x0000001C, 0x335F7376, 0x4D00305F,
   0x6F726369, 0x74666F73, 0x29522820, 0x534C4820, 0x6853204C, 0x72656461,
   0x6D6F4320, 0x656C6970, 0x30312072, 0xAB00312E, 0x05000051, 0xA00F0000,
   0x00000000, 0x3F800000, 0x00000000, 0x00000000, 0x0200001F, 0x80000000,
   0x900F0000, 0x0200001F, 0x80000000, 0xE00F0000, 0x0200001F, 0x80080005,
   0xE00F0001, 0x0200001F, 0x8001000C, 0xE00F0002, 0x0200001F, 0x80010007,
   0xE00F0003, 0x0200001F, 0x80010006, 0xE00F0004, 0x02000001, 0xE00F0000,
   0x90E40000, 0x02000001, 0xE00F0001, 0xA0400000, 0x02000001, 0xE00F0002,
   0xA0100000, 0x02000001, 0xE00F0003, 0xA0040000, 0x02000001, 0xE00F0004,
   0xA0010000, 0x0000FFFF,
};
static const DWORD g_tri_ps30_vary[] = {
   0xFFFF0300, 0x0014FFFE, 0x42415443, 0x0000001C, 0x00000023, 0xFFFF0300,
   0x00000000, 0x00000000, 0x00000100, 0x0000001C, 0x335F7370, 0x4D00305F,
   0x6F726369, 0x74666F73, 0x29522820, 0x534C4820, 0x6853204C, 0x72656461,
   0x6D6F4320, 0x656C6970, 0x30312072, 0xAB00312E, 0x05000051, 0xA00F0000,
   0x40000000, 0x3F800000, 0x00000000, 0x00000000, 0x0200001F, 0x80010006,
   0x900F0000, 0x0200001F, 0x80010007, 0x900F0001, 0x0200001F, 0x8001000C,
   0x900F0002, 0x0200001F, 0x80080005, 0x900F0003, 0x02000001, 0x800F0000,
   0x90E40000, 0x03000002, 0x800F0000, 0x80E40000, 0x90E40001, 0x03000002,
   0x800F0000, 0x80E40000, 0x90E40002, 0x03000002, 0x800F0000, 0x80E40000,
   0x90E40003, 0x02000001, 0x80010001, 0x90000000, 0x02000001, 0x80020001,
   0x90550001, 0x02000001, 0x80040001, 0x90AA0002, 0x02000001, 0x80080001,
   0x90FF0003, 0x04000004, 0x801F0000, 0x80E40001, 0xA0000000, 0x81E40000,
   0x03000005, 0x80070800, 0x80FF0000, 0x80E40000, 0x02000001, 0x80080800,
   0xA0550000, 0x0000FFFF,
};

/* 四组着色器版本与各组颜色：颜色不同，读回值能对上哪一组运行过。 */
#define TRI_GROUPS 4
static const struct {
   const DWORD *vs;
   const DWORD *ps;
   const char *name;  /* 组名：打进日志行 */
   unsigned long match; /* 读回期望值（去掉 Alpha 的 24 位色） */
} g_tri_groups[TRI_GROUPS] = {
   { g_tri_vs11, g_tri_ps14, "vs_1_1/ps_1_4", 0x0000FF00ul }, /* 绿 */
   { g_tri_vs20, g_tri_ps20, "vs_2_0/ps_2_0", 0x000000FFul }, /* 蓝 */
   { g_tri_vs30, g_tri_ps30, "vs_3_0/ps_3_0", 0x00FFFF00ul }, /* 黄 */
   { g_tri_vs30_vary, g_tri_ps30_vary, "vs_3_0/ps_3_0 tangent1/binormal1/depth1/texcoord8", 0x00FFFFFFul }, /* 白 */
};

/* 三角形顶点：像素 (72,180)、(184,180)、(128,76) 的中心换算成 NDC（视口 256x256，w=1、z=0.5，
   没有深度缓冲，z 不参与判定）。x = (像素中心 x - 128)/128，y = 1 - 像素中心 y/128。 */
static const float g_tri_verts[3][4] = {
   { (72.5f - 128.0f) / 128.0f, 1.0f - 180.5f / 128.0f, 0.5f, 1.0f },
   { (184.5f - 128.0f) / 128.0f, 1.0f - 180.5f / 128.0f, 0.5f, 1.0f },
   { (128.5f - 128.0f) / 128.0f, 1.0f - 76.5f / 128.0f, 0.5f, 1.0f },
};

/* 手写 ps_1_4 的令牌流逐字段核对（"单测核对令牌"；d3d9probe 没有宿主单测
   框架，核对随 -tri 每次执行，tri_tokens 判据记结果）。返回 1 = 十一个令牌全部符合。 */
static int
check_ps14_tokens(void)
{
   static const struct { int idx; const char *what; DWORD want; } fixed[] = {
      { 0, "version ps_1_4", 0xFFFF0104ul },
      { 1, "DEF opcode", 0x00000051ul },
      { 2, "DEF dest c0", 0xA00F0000ul },
      { 7, "MOV opcode", 0x00000001ul },
      { 8, "MOV dest r0", 0x800F0000ul },
      { 9, "MOV src c0", 0xA0E40000ul },
      { 10, "END", 0x0000FFFFul },
   };
   /* def 的四个浮点：绿 = (0, 1, 0, 1) */
   static const struct { int idx; const char *what; unsigned long want; } floats[4] = {
      { 3, "def x", 0x00000000ul }, { 4, "def y", 0x3F800000ul },
      { 5, "def z", 0x00000000ul }, { 6, "def w", 0x3F800000ul },
   };
   for (int i = 0; i < 7; i++) {
      if (g_tri_ps14[fixed[i].idx] != fixed[i].want) {
         printf("  tri_tokens: ps_1_4 token[%d] %s got=0x%08lx want=0x%08lx\n", fixed[i].idx, fixed[i].what,
                (unsigned long)g_tri_ps14[fixed[i].idx], fixed[i].want);
         return 0;
      }
   }
   for (int i = 0; i < 4; i++) {
      if ((unsigned long)g_tri_ps14[floats[i].idx] != floats[i].want) {
         printf("  tri_tokens: ps_1_4 token[%d] %s got=0x%08lx want=0x%08lx\n", floats[i].idx, floats[i].what,
                (unsigned long)g_tri_ps14[floats[i].idx], floats[i].want);
         return 0;
      }
   }
   return 1;
}

/* -tri 前置没过时，每组的四项（画、屏上两点、读回）一起跳过 */
static void
skip_tri_groups(void)
{
   char nm[16];
   for (int g = 1; g <= TRI_GROUPS; g++) {
      snprintf(nm, sizeof(nm), "tri_draw%d", g);
      test_skip(nm);
      snprintf(nm, sizeof(nm), "tri_scr_in%d", g);
      test_skip(nm);
      snprintf(nm, sizeof(nm), "tri_scr_bg%d", g);
      test_skip(nm);
      snprintf(nm, sizeof(nm), "tri_read%d", g);
      test_skip(nm);
   }
}

/* -tri 首帧之前的屏上取点，只打一行 tri_screen_pre:，不进 TEST 判据（开发板判据拿它作 -tri 这一步的前提）。
   窗口刚显示、还没有任何 Present 时，客户区是窗口类画刷的深灰 64,64,64：GDI 把它画进窗口的重定向位图，经 DWM
   合成上屏，与 D3D 无关（取样在 CreateDeviceEx 之前，设备建不建得成都不影响这一行）。这时整屏 DC 的客户区角点
   (8,8) 对上深灰（容差同 tri_screen 的 ±4）即桌面合成在工作，live=1；对不上即 DWM 没在把窗口合成到屏上，live=0，
   后面 tri_scr_in/bg 的失败不是本驱动的呈现回归，开发板判据判这一步 INVALID 而不是 FAIL。
   由来：开发板上同一批前一片的手动整卡慢复位（gpudiag engine reset）把 dwm 的组置 DEAD，dwm 交的帧全被
   作废、收不到设备丢失，直到下次重启 GPU 设备；那段时间里 -tri 四幅读回全对、屏上 8 个点连窗口角点都是 0,0,0。
   画面不变（静止的深灰窗口多显示至多 1 秒），不加闪烁。 */
static void
tri_screen_pre(HWND w)
{
   const DWORD t0 = GetTickCount();
   LONG x = 0, y = 0;
   COLORREF c = CLR_INVALID;
   int live = 0, tries = 0;
   char s[16];
   for (;;) {
      pump_for_ms(TRI_PRE_STEP_MS);
      dwm_settle();
      c = screen_px(w, TRI_CORNER_X, TRI_CORNER_Y, &x, &y);
      tries++;
      live = screen_px_near(c, TRI_BG, TRI_SCREEN_TOL);
      if (live || GetTickCount() - t0 >= TRI_PRE_MS)
         break;
   }
   printf("  tri_screen_pre: corner=(%d,%d)@(%ld,%ld) = %s want ~%lu,%lu,%lu (tol %d, %d tries in %lu ms, before the "
          "first Present) live=%d\n",
          TRI_CORNER_X, TRI_CORNER_Y, (long)x, (long)y, screen_px_str(c, s, sizeof(s)), (TRI_BG >> 16) & 0xFF,
          (TRI_BG >> 8) & 0xFF, TRI_BG & 0xFF, TRI_SCREEN_TOL, tries, (unsigned long)(GetTickCount() - t0), live);
}

/* ---- -tri：四组着色器画三角形并读回 --------------------------------------------------------------- */
static void
run_tri(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DVertexShader9 *vs[TRI_GROUPS] = { NULL };
   IDirect3DPixelShader9 *ps[TRI_GROUPS] = { NULL };
   IDirect3DVertexDeclaration9 *decl = NULL;
   IDirect3DSurface9 *rt = NULL, *mem = NULL;
   HRESULT hr = E_FAIL;
   int shaders_ok;

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("tri_window");
      test_skip("tri_decl");
      test_skip("tri_tokens");
      skip_tri_groups();
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  tri: %u adapters, running on adapter %u only\n", n, g_adapter);

   /* 令牌核对先运行：它不依赖设备，放在最前面，手写字节码有错时先报这一项 */
   g_step = "tri_tokens";
   test_result(check_ps14_tokens(), "tri_tokens");

   g_step = "tri_window";
   w = make_tri_window();
   if (!w) {
      printf("ERROR: CreateWindowExA for the visible window failed gle=%lu\n", (unsigned long)GetLastError());
   } else {
      D3DPRESENT_PARAMETERS pp;
      /* 第一帧 Present 之前先判桌面合成在不在：角点应是类画刷的深灰（见 tri_screen_pre 的注释） */
      g_step = "tri_screen_pre";
      tri_screen_pre(w);
      g_step = "tri_window";
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      /* COPY：Present 之后后备缓冲内容保留，GetRenderTargetData 读回才有定义（DISCARD 不保证） */
      pp.SwapEffect = D3DSWAPEFFECT_COPY;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_UNKNOWN; /* 窗口模式跟桌面格式 */
      pp.hDeviceWindow = w;
      hr = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev);
      printf("  adapter[%u]: CreateDeviceEx(HAL, copy, visible) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr, (void *)dev);
   }
   test_hr(SUCCEEDED(hr) && dev, "tri_window", hr);
   if (!dev) {
      if (w) {
         ShowWindow(w, SW_HIDE);
         DestroyWindow(w);
      }
      test_skip("tri_decl");
      skip_tri_groups();
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }
   tri_display_line(w); /* 活动路径数与 DPI，只记录（见该函数注释） */

   /* 顶点声明：一个 FLOAT4 POSITION 元素。vs_1_1 按固定映射 POSITION 落 v0，vs_2_0/3_0 按字节码
      dcl_position 落 v0，四组共用。八份着色器一并建成，任何一个失败 tri_decl 记 FAIL。 */
   g_step = "tri_decl";
   shaders_ok = 1;
   {
      D3DVERTEXELEMENT9 ve[2] = {
         { 0, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
         D3DDECL_END(),
      };
      hr = dev->lpVtbl->CreateVertexDeclaration(dev, ve, &decl);
      printf("  tri: CreateVertexDeclaration hr=0x%08lx\n", (unsigned long)hr);
      if (FAILED(hr))
         shaders_ok = 0;
      for (int g = 0; g < TRI_GROUPS; g++) {
         HRESULT h1 = SUCCEEDED(hr) ? dev->lpVtbl->CreateVertexShader(dev, g_tri_groups[g].vs, &vs[g]) : hr;
         HRESULT h2 = SUCCEEDED(h1) ? dev->lpVtbl->CreatePixelShader(dev, g_tri_groups[g].ps, &ps[g]) : h1;
         printf("  tri: CreateVertexShader/CreatePixelShader [%d] %s hr=0x%08lx/0x%08lx\n", g, g_tri_groups[g].name,
                (unsigned long)h1, (unsigned long)h2);
         if (FAILED(h1) || FAILED(h2))
            shaders_ok = 0;
      }
   }
   test_result(shaders_ok && decl, "tri_decl");
   if (!shaders_ok || !decl) {
      skip_tri_groups();
      goto cleanup;
   }

   for (int g = 0; g < TRI_GROUPS; g++) {
      char draw_nm[16], read_nm[16];
      DWORD t_present = 0;  /* 这一幅 Present 返回的时刻（GetTickCount），保持末尾那次取点按它算毫秒 */
      int early_in_ok = 0;  /* 300 ms 那次三角形中心对上了本组颜色 */
      snprintf(draw_nm, sizeof(draw_nm), "tri_draw%d", g + 1);
      snprintf(read_nm, sizeof(read_nm), "tri_read%d", g + 1);

      g_step = "tri_draw";
      {
         HRESULT h1 = dev->lpVtbl->BeginScene(dev);
         HRESULT h2 = SUCCEEDED(h1) ? dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0)
                                    : h1;
         HRESULT h3 = SUCCEEDED(h2) ? dev->lpVtbl->SetVertexDeclaration(dev, decl) : h2;
         HRESULT h4 = SUCCEEDED(h3) ? dev->lpVtbl->SetVertexShader(dev, vs[g]) : h3;
         HRESULT h5 = SUCCEEDED(h4) ? dev->lpVtbl->SetPixelShader(dev, ps[g]) : h4;
         /* 关闭背面剔除：四组顶点顺序一致，剔除方向不由探针判定，交给读回判 */
         HRESULT h6 = SUCCEEDED(h5) ? dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE) : h5;
         HRESULT h7 = SUCCEEDED(h6)
                         ? dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, g_tri_verts, 4 * sizeof(float))
                         : h6;
         HRESULT h8 = SUCCEEDED(h7) ? dev->lpVtbl->EndScene(dev) : h7;
         HRESULT h9 = SUCCEEDED(h8) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : h8;
         t_present = GetTickCount();
         printf("  tri[%d] %s color=0x%08lx: Begin/Clear/Decl/Vs/Ps/Cull/Draw/End/Present = "
                "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
                g, g_tri_groups[g].name, TRI_BG, (unsigned long)h1, (unsigned long)h2, (unsigned long)h3,
                (unsigned long)h4, (unsigned long)h5, (unsigned long)h6, (unsigned long)h7, (unsigned long)h8,
                (unsigned long)h9);
         test_hr(SUCCEEDED(h9), draw_nm, h9);
      }

      /* 防闪烁：每幅画面保持约 1.1 秒（至少 1 秒），期间没有别的变化；Linkr 截图在这 1.1 秒里做。
        保持到约 300 ms 时在屏上取两点，取完接着保持剩下的时长，画面不变。 */
      g_step = "tri_hold";
      pump_for_ms(TRI_SCREEN_MS);

      g_step = "tri_screen";
      {
         char in_nm[16], bg_nm[16];
         LONG ix = 0, iy = 0, bx = 0, by = 0;
         COLORREF ci, cb;
         int in_ok, bg_ok;
         snprintf(in_nm, sizeof(in_nm), "tri_scr_in%d", g + 1);
         snprintf(bg_nm, sizeof(bg_nm), "tri_scr_bg%d", g + 1);
         dwm_settle();
         ci = screen_px(w, TRI_IN_X, TRI_IN_Y, &ix, &iy);
         cb = screen_px(w, TRI_CORNER_X, TRI_CORNER_Y, &bx, &by);
         in_ok = screen_px_near(ci, g_tri_groups[g].match, TRI_SCREEN_TOL);
         bg_ok = screen_px_near(cb, TRI_BG, TRI_SCREEN_TOL);
         early_in_ok = in_ok;
         if (ci != CLR_INVALID && cb != CLR_INVALID) {
            printf("  tri_screen[%d]: %u ms after Present, screen px in=(%d,%d)@(%ld,%ld) = %u,%u,%u want ~%lu,%lu,%lu; "
                   "corner=(%d,%d)@(%ld,%ld) = %u,%u,%u want ~%lu,%lu,%lu (tol %d)\n",
                   g, (unsigned)TRI_SCREEN_MS, TRI_IN_X, TRI_IN_Y, (long)ix, (long)iy, GetRValue(ci), GetGValue(ci),
                   GetBValue(ci), (g_tri_groups[g].match >> 16) & 0xFF, (g_tri_groups[g].match >> 8) & 0xFF,
                   g_tri_groups[g].match & 0xFF, TRI_CORNER_X, TRI_CORNER_Y, (long)bx, (long)by, GetRValue(cb),
                   GetGValue(cb), GetBValue(cb), (TRI_BG >> 16) & 0xFF, (TRI_BG >> 8) & 0xFF, TRI_BG & 0xFF,
                   TRI_SCREEN_TOL);
         } else {
            printf("  tri_screen[%d]: screen px readback: CLR_INVALID (in %s, corner %s; screen (%ld,%ld) and (%ld,%ld))\n",
                   g, ci == CLR_INVALID ? "invalid" : "ok", cb == CLR_INVALID ? "invalid" : "ok", (long)ix, (long)iy,
                   (long)bx, (long)by);
         }
         test_result(in_ok, in_nm);
         test_result(bg_ok, bg_nm);
      }

      g_step = "tri_hold";
      pump_for_ms(TRI_HOLD_MS - TRI_SCREEN_MS);

      /* 诊断，只打印、不进判据：保持结束、读回之前再取一次屏上两点（同样先 DwmFlush 三次）。300 ms 那次没对上时，
         这里对上 = 这一帧晚到（late）；仍是上一幅的颜色 = 这一帧整段保持里都没上屏（never-prev，第 1 幅的"上一幅"
         是深灰底）；两样都不是 = never。300 ms 那次对上了是 on-time，这次反而不对是 lost。画面不变，不加闪烁。 */
      g_step = "tri_screen_late";
      {
         LONG lx = 0, ly = 0, lbx = 0, lby = 0;
         const unsigned long want = g_tri_groups[g].match;
         const unsigned long prev = g > 0 ? g_tri_groups[g - 1].match : TRI_BG;
         COLORREF li, lb;
         int late_ok, late_prev;
         char s_in[16], s_bg[16];
         const char *verdict;
         dwm_settle();
         li = screen_px(w, TRI_IN_X, TRI_IN_Y, &lx, &ly);
         lb = screen_px(w, TRI_CORNER_X, TRI_CORNER_Y, &lbx, &lby);
         late_ok = screen_px_near(li, want, TRI_SCREEN_TOL);
         late_prev = !late_ok && screen_px_near(li, prev, TRI_SCREEN_TOL);
         if (early_in_ok)
            verdict = late_ok ? "on-time" : "lost";
         else
            verdict = late_ok ? "late" : (late_prev ? "never-prev" : "never");
         printf("  tri_late[%d]: ms=%lu in=(%d,%d)@(%ld,%ld) px=%s want=%lu,%lu,%lu prev=%lu,%lu,%lu "
                "corner=(%d,%d)@(%ld,%ld) px=%s early=%s late=%s verdict=%s (diagnostic only, not judged)\n",
                g, (unsigned long)(GetTickCount() - t_present), TRI_IN_X, TRI_IN_Y, (long)lx, (long)ly,
                screen_px_str(li, s_in, sizeof(s_in)), (want >> 16) & 0xFF, (want >> 8) & 0xFF, want & 0xFF,
                (prev >> 16) & 0xFF, (prev >> 8) & 0xFF, prev & 0xFF, TRI_CORNER_X, TRI_CORNER_Y, (long)lbx, (long)lby,
                screen_px_str(lb, s_bg, sizeof(s_bg)), early_in_ok ? "ok" : "miss", late_ok ? "ok" : "miss", verdict);
      }

      g_step = "tri_read";
      {
         D3DSURFACE_DESC rtd;
         memset(&rtd, 0, sizeof(rtd));
         HRESULT h1 = dev->lpVtbl->GetRenderTarget(dev, 0, &rt);
         if (SUCCEEDED(h1))
            h1 = rt->lpVtbl->GetDesc(rt, &rtd);
         HRESULT h2 = SUCCEEDED(h1)
                         ? dev->lpVtbl->CreateOffscreenPlainSurface(dev, rtd.Width, rtd.Height, rtd.Format,
                                                                    D3DPOOL_SYSTEMMEM, &mem, NULL)
                         : h1;
         HRESULT h3 = SUCCEEDED(h2) ? dev->lpVtbl->GetRenderTargetData(dev, rt, mem) : h2;
         int match = 0;
         unsigned long got_in = 0, got_out = 0;
         if (SUCCEEDED(h3)) {
            if (rtd.Format != D3DFMT_X8R8G8B8 && rtd.Format != D3DFMT_A8R8G8B8) {
               printf("ERROR: -tri readback: backbuffer format 0x%08lx is neither X8R8G8B8 nor A8R8G8B8, "
                      "pixel compare unsupported\n",
                      (unsigned long)rtd.Format);
            } else {
               D3DLOCKED_RECT lr;
               HRESULT h4 = mem->lpVtbl->LockRect(mem, &lr, NULL, D3DLOCK_READONLY);
               if (SUCCEEDED(h4)) {
                  const unsigned char *row_in = (const unsigned char *)lr.pBits + (size_t)TRI_IN_Y * (size_t)lr.Pitch;
                  const unsigned char *row_out = (const unsigned char *)lr.pBits + (size_t)TRI_OUT_Y * (size_t)lr.Pitch;
                  /* X8R8G8B8/A8R8G8B8 小端内存字节序是 B,G,R,X；按字节拼，X/Alpha 位不查 */
                  got_in = (unsigned long)row_in[TRI_IN_X * 4] | ((unsigned long)row_in[TRI_IN_X * 4 + 1] << 8) |
                           ((unsigned long)row_in[TRI_IN_X * 4 + 2] << 16);
                  got_out = (unsigned long)row_out[TRI_OUT_X * 4] | ((unsigned long)row_out[TRI_OUT_X * 4 + 1] << 8) |
                            ((unsigned long)row_out[TRI_OUT_X * 4 + 2] << 16);
                  mem->lpVtbl->UnlockRect(mem);
                  match = (got_in == g_tri_groups[g].match) && (got_out == TRI_BG);
               } else {
                  h3 = h4;
               }
            }
         }
         printf("  tri_read[%d]: in=(%d,%d) got=0x%08lx want=0x%08lx out=(%d,%d) got=0x%08lx want=0x%08lx "
                "match=%s %lux%lu format=0x%08lx\n",
                g, TRI_IN_X, TRI_IN_Y, got_in, g_tri_groups[g].match, TRI_OUT_X, TRI_OUT_Y, got_out, TRI_BG,
                match ? "yes" : "no", (unsigned long)rtd.Width, (unsigned long)rtd.Height, (unsigned long)rtd.Format);
         if (!match && FAILED(h3))
            printf("  tri_read[%d]: API failure hr=0x%08lx\n", g, (unsigned long)h3);
         test_result(match, read_nm);
      }
      /* 两个表面每组新取，读完就放，下一组再取（GetRenderTarget 每次加引用） */
      if (mem) {
         mem->lpVtbl->Release(mem);
         mem = NULL;
      }
      if (rt) {
         rt->lpVtbl->Release(rt);
         rt = NULL;
      }
   }

cleanup:
   /* 先隐藏再释放设备，窗口不会在销毁瞬间闪回别的颜色（-clear 同款顺序） */
   if (w)
      ShowWindow(w, SW_HIDE);
   if (rt)
      rt->lpVtbl->Release(rt);
   if (mem)
      mem->lpVtbl->Release(mem);
   for (int g = 0; g < TRI_GROUPS; g++) {
      if (vs[g])
         vs[g]->lpVtbl->Release(vs[g]);
      if (ps[g])
         ps[g]->lpVtbl->Release(ps[g]);
   }
   if (decl)
      decl->lpVtbl->Release(decl);
   if (dev)
      dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -ff：固定功能三角形，依次开光照、雾、两级纹理阶段 --------------
 * 不给任何着色器：SetFVF 走固定功能 T&L，颜色由纹理阶段状态与渲染状态决定。四相各只开被测的一项，
 * 互不叠加——雾全开时读回只能是雾色，叠加会让后面的相读不出自己的结果；各相只开被测的一项。
 *
 * 顶点：D3DFVF_XYZ|NORMAL|DIFFUSE|TEX1（9 个 float），未变换顶点交给固定功能。世界/观察/投影都是单位阵，
 * 顶点坐标与 -tri 同一位置的三角形（像素 (72,180)、(184,180)、(128,76)），读回点内 (128,145)、外 (24,40)。
 *
 * 各相的取值与判定依据：
 *   base  光照关、阶段 0 SELECTARG1/DIFFUSE：颜色 = 顶点色，无混合无舍入。
 *   light 一盏白色平行光 Direction=(0,0,1)（向 +z 行进），顶点法线 (0,0,-1)（朝向相机），N·L = 1，
 *         漫反射源是顶点色（D3DMCS_COLOR1，D3D9 缺省），环境项 = 材质环境色 × (全局环境色 0 + 灯环境色 0) = 0，
 *         高光关。颜色 = 顶点色 × 白光 × 1，8 位量化不引入舍入差。
 *   fog   线性雾 start=0.4、end=0.49：顶点 z=0.5，按视图深度或欧氏距离取都 >= end，雾因子
 *         f=(end-d)/(end-start) 夹到 0，读回 = 纯雾色（与运行时取哪种深度无关，两种都全雾）。
 *   tex   阶段 0 MODULATE(TEXTURE, DIFFUSE)、阶段 1 MODULATE(TEXTURE, CURRENT)：颜色 = 顶点色(白) ×
 *         tex0(255,128,0) × tex1(255,255,0) = (255,128,0)，每步乘数都是 0/128/255，8 位量化不引入舍入差。
 *   顶点全在 z=0.5 平面上，同一相内雾因子逐顶点相同，插值不产生中间值。
 */
#define FF_FOG_COLOR 0x000000FFul      /* 雾色蓝：D3DCOLOR_XRGB(0,0,255)，读回拼包同值 */
#define FF_FOG_START 0.4f
#define FF_FOG_END 0.49f
#define FF_FVF (D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE | D3DFVF_TEX1)

static const struct {
   const char *name;    /* 相名：打进日志行 */
   unsigned long color; /* 顶点漫反射，D3DCOLOR_XRGB（内存里 AARRGGBB） */
   unsigned long want;  /* 内点期望读回：B | G<<8 | R<<16（与 XRGB 拼包同序，Alpha 不查） */
   int light, fog, tex; /* 本相开哪一项 */
} g_ff_phases[4] = {
   { "base", 0x0000FF00ul, 0x0000FF00ul, 0, 0, 0 }, /* 绿 */
   { "light", 0x00FFFF00ul, 0x00FFFF00ul, 1, 0, 0 }, /* 青 */
   { "fog", 0x0000FF00ul, FF_FOG_COLOR, 0, 1, 0 },   /* 顶点绿，读回雾色蓝 */
   { "tex", 0x00FFFFFFul, 0x00FF8000ul, 0, 0, 1 },   /* 顶点白，读回橙 */
};

/* 三角形顶点位置：与 -tri 同一 NDC（视口 256x256，w=1、z=0.5，没有深度缓冲）。
   法线全 (0,0,-1)；纹理坐标 (0,0)/(1,0)/(0,1)，4x4 纹理每个纹素同色，坐标值不影响读回。 */
static const float g_ff_pos[3][3] = {
   { (72.5f - 128.0f) / 128.0f, 1.0f - 180.5f / 128.0f, 0.5f },
   { (184.5f - 128.0f) / 128.0f, 1.0f - 180.5f / 128.0f, 0.5f },
   { (128.5f - 128.0f) / 128.0f, 1.0f - 76.5f / 128.0f, 0.5f },
};
static const float g_ff_uv[3][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f } };

/* float <-> DWORD（SetRenderState 的 FOGSTART/FOGEND 按 DWORD 传浮点位型） */
static DWORD
ff_f2d(float f)
{
   union {
      float f;
      DWORD d;
   } u;
   u.f = f;
   return u.d;
}

/* 建一张 4x4 A8R8G8B8 单色纹理。上传走经典路径：SYSTEMMEM 纹理锁内存填色，UpdateTexture 拷进
   DEFAULT 纹理供采样。不走 MANAGED——电脑上实测 D3D9On12 建 MANAGED 纹理失败（见输出原文），
   SYSTEMMEM+DEFAULT 是各驱动都有的口。每步返回码打在一行里。返回 1 = 建成并填好。 */
static int
ff_make_texture(IDirect3DDevice9Ex *dev, unsigned r, unsigned g, unsigned b, const char *tag,
                IDirect3DTexture9 **out)
{
   IDirect3DTexture9 *sys = NULL;
   D3DLOCKED_RECT lr;
   HRESULT h1, h2, h3, h4, h5;
   int y, x;
   *out = NULL;
   h1 = dev->lpVtbl->CreateTexture(dev, 4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
   h2 = SUCCEEDED(h1) ? sys->lpVtbl->LockRect(sys, 0, &lr, NULL, 0) : h1;
   h3 = h2;
   if (SUCCEEDED(h2)) {
      /* A8R8G8B8 小端内存字节序是 B,G,R,A；行距按 Pitch，不假设紧排 */
      for (y = 0; y < 4; y++) {
         unsigned char *row = (unsigned char *)lr.pBits + (size_t)y * (size_t)lr.Pitch;
         for (x = 0; x < 4; x++) {
            row[x * 4 + 0] = (unsigned char)b;
            row[x * 4 + 1] = (unsigned char)g;
            row[x * 4 + 2] = (unsigned char)r;
            row[x * 4 + 3] = 0xFF;
         }
      }
      h3 = sys->lpVtbl->UnlockRect(sys, 0);
   }
   h4 = SUCCEEDED(h3) ? dev->lpVtbl->CreateTexture(dev, 4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, out, NULL)
                      : h3;
   h5 = SUCCEEDED(h4) ? dev->lpVtbl->UpdateTexture(dev, (IDirect3DBaseTexture9 *)sys, (IDirect3DBaseTexture9 *)(*out))
                      : h4;
   printf("  ff: texture %s (%u,%u,%u) SysMem create/lock/unlock + Default create/update = "
          "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
          tag, r, g, b, (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4,
          (unsigned long)h5);
   if (sys)
      sys->lpVtbl->Release(sys);
   if (FAILED(h5) && *out) {
      (*out)->lpVtbl->Release(*out);
      *out = NULL;
   }
   return SUCCEEDED(h5) && *out != NULL;
}

/* -ff 读回内、外两点的 24 位拼包值（B | G<<8 | R<<16；Alpha 不查）。
   返回 1 = 两点都取到；0 = API 或格式失败（原因已在行内打出，*last_hr 带最后一个返回码）。 */
static int
ff_read_two_points(IDirect3DDevice9Ex *dev, unsigned long *got_in, unsigned long *got_out, HRESULT *last_hr)
{
   IDirect3DSurface9 *rt = NULL, *mem = NULL;
   D3DSURFACE_DESC rtd;
   HRESULT h1, h2, h3;
   int ok = 0;
   *got_in = 0;
   *got_out = 0;
   *last_hr = E_FAIL;
   memset(&rtd, 0, sizeof(rtd));
   h1 = dev->lpVtbl->GetRenderTarget(dev, 0, &rt);
   if (SUCCEEDED(h1))
      h1 = rt->lpVtbl->GetDesc(rt, &rtd);
   h2 = SUCCEEDED(h1)
           ? dev->lpVtbl->CreateOffscreenPlainSurface(dev, rtd.Width, rtd.Height, rtd.Format, D3DPOOL_SYSTEMMEM,
                                                      &mem, NULL)
           : h1;
   h3 = SUCCEEDED(h2) ? dev->lpVtbl->GetRenderTargetData(dev, rt, mem) : h2;
   *last_hr = h3;
   if (SUCCEEDED(h3)) {
      if (rtd.Format != D3DFMT_X8R8G8B8 && rtd.Format != D3DFMT_A8R8G8B8) {
         printf("ERROR: -ff readback: backbuffer format 0x%08lx is neither X8R8G8B8 nor A8R8G8B8, "
                "pixel compare unsupported\n",
                (unsigned long)rtd.Format);
      } else {
         D3DLOCKED_RECT lr;
         HRESULT h4 = mem->lpVtbl->LockRect(mem, &lr, NULL, D3DLOCK_READONLY);
         if (SUCCEEDED(h4)) {
            const unsigned char *row_in = (const unsigned char *)lr.pBits + (size_t)TRI_IN_Y * (size_t)lr.Pitch;
            const unsigned char *row_out = (const unsigned char *)lr.pBits + (size_t)TRI_OUT_Y * (size_t)lr.Pitch;
            /* X8R8G8B8/A8R8G8B8 小端内存字节序是 B,G,R,X；按字节拼，X/Alpha 位不查 */
            *got_in = (unsigned long)row_in[TRI_IN_X * 4] | ((unsigned long)row_in[TRI_IN_X * 4 + 1] << 8) |
                      ((unsigned long)row_in[TRI_IN_X * 4 + 2] << 16);
            *got_out = (unsigned long)row_out[TRI_OUT_X * 4] | ((unsigned long)row_out[TRI_OUT_X * 4 + 1] << 8) |
                       ((unsigned long)row_out[TRI_OUT_X * 4 + 2] << 16);
            mem->lpVtbl->UnlockRect(mem);
            ok = 1;
         } else {
            *last_hr = h4;
         }
      }
   }
   if (mem)
      mem->lpVtbl->Release(mem);
   if (rt)
      rt->lpVtbl->Release(rt);
   return ok;
}

/* 看用户态日志：扫本进程自己的 UMD 用户态日志里的 "$FF"，如实打印有没有、有几条、首条是什么。
   UMD 是进程内 DLL，日志路径带本进程 pid（Debug.cpp）；运行时把固定功能转成带 $FF 注释
   （fourCC '$','F','F','\0'）的着色器时，只有收方（UMD）看得到字节码，探针只能经这份日志判。
   电脑 -warp 路没有本项目的 UMD，文件不存在，照实打 not found。同一行另打 umd_devices=（本进程
   在本驱动上建了几个设备，数 "panfrost screen ok" 行）：为 0 时运行时根本没把着色器交给本驱动
   （设备建在别的适配器上，例如板上的 Microsoft Basic Render Driver），$FF 行为 0 不说明运行时
   不代转。这行是记录不是判据：不计入 pass/fail（UMD 侧写什么行是 D3D9 前端的事）。 */
static void
report_umd_ff_log(void)
{
   char path[MAX_PATH];
   FILE *f;
   char line[512];
   int hits = 0, screens = 0;
   char first[128];
   snprintf(path, sizeof(path), "C:\\rock5t\\tmp\\d3d10umd-%lu.log", (unsigned long)GetCurrentProcessId());
   f = fopen(path, "rb");
   if (!f) {
      printf("ff_umdlog: %s not found (no rk3588 UMD file log in this process)\n", path);
      return;
   }
   first[0] = 0;
   while (fgets(line, sizeof(line), f)) {
      /* 同 pid 复用时文件里有更早进程的段落：每遇到段头就从零数，只数本进程这一段 */
      if (strncmp(line, "=== d3d10umd X1 log, pid", 24) == 0) {
         hits = 0;
         screens = 0;
         first[0] = 0;
         continue;
      }
      /* 本驱动每建一个设备写一行 "panfrost screen ok"：数它判 D3D9 设备是不是建在本驱动上 */
      if (strstr(line, "panfrost screen ok"))
         screens++;
      if (strstr(line, "$FF")) {
         if (hits == 0) {
            size_t n = strcspn(line, "\r\n");
            if (n >= sizeof(first))
               n = sizeof(first) - 1;
            memcpy(first, line, n);
            first[n] = 0;
         }
         hits++;
      }
   }
   fclose(f);
   printf("ff_umdlog: %s hits=%d umd_devices=%d", path, hits, screens);
   if (hits > 0)
      printf(" first=\"%s\"", first);
   else if (screens == 0)
      printf(" (no device of this process was created on the rk3588 UMD, so it never saw a shader; see the "
             "d3d9: using adapter line)");
   else
      printf(" (no $FF record in this log yet)");
   printf("\n");
}

/* ---- -ff：四相固定功能三角形与读回 ------------------------------------------------------------- */
static void
run_ff(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DTexture9 *tex0 = NULL, *tex1 = NULL;
   HRESULT hr = E_FAIL;
   int i, tex_ok, state_ok;
   D3DLIGHT9 light;
   D3DMATRIX ident;
   char draw_nm[16], read_nm[16];

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("ff_window");
      test_skip("ff_texobj");
      test_skip("ff_state");
      test_skip("ff_draw1");
      test_skip("ff_read1");
      test_skip("ff_draw2");
      test_skip("ff_read2");
      test_skip("ff_draw3");
      test_skip("ff_read3");
      test_skip("ff_draw4");
      test_skip("ff_read4");
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  ff: %u adapters, running on adapter %u only\n", n, g_adapter);

   g_step = "ff_window";
   w = make_ff_window();
   if (!w) {
      printf("ERROR: CreateWindowExA for the visible window failed gle=%lu\n", (unsigned long)GetLastError());
   } else {
      D3DPRESENT_PARAMETERS pp;
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      /* COPY：Present 之后后备缓冲内容保留，GetRenderTargetData 读回才有定义（DISCARD 不保证） */
      pp.SwapEffect = D3DSWAPEFFECT_COPY;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_UNKNOWN; /* 窗口模式跟桌面格式 */
      pp.hDeviceWindow = w;
      hr = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev);
      printf("  adapter[%u]: CreateDeviceEx(HAL, copy, visible) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr, (void *)dev);
   }
   test_hr(SUCCEEDED(hr) && dev, "ff_window", hr);
   if (!dev) {
      if (w) {
         ShowWindow(w, SW_HIDE);
         DestroyWindow(w);
      }
      test_skip("ff_texobj");
      test_skip("ff_state");
      test_skip("ff_draw1");
      test_skip("ff_read1");
      test_skip("ff_draw2");
      test_skip("ff_read2");
      test_skip("ff_draw3");
      test_skip("ff_read3");
      test_skip("ff_draw4");
      test_skip("ff_read4");
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 两级纹理阶段的两张 4x4 单色纹理：tex0 橙 (255,128,0)、tex1 黄 (255,255,0)，乘积仍是橙 */
   g_step = "ff_texobj";
   tex_ok = ff_make_texture(dev, 255, 128, 0, "tex0", &tex0) && ff_make_texture(dev, 255, 255, 0, "tex1", &tex1);
   test_result(tex_ok, "ff_texobj");

   /* 各相公共状态：剔除关、雾参数（开不开由各相的 FOGENABLE 决定）、一盏白平行光、FVF、单位矩阵 */
   memset(&light, 0, sizeof(light));
   light.Type = D3DLIGHT_DIRECTIONAL;
   light.Diffuse.r = light.Diffuse.g = light.Diffuse.b = 1.0f;
   light.Diffuse.a = 1.0f;
   light.Direction.z = 1.0f; /* 向 +z 行进，照到法线 (0,0,-1) 的前向面，N·L = 1 */
   memset(&ident, 0, sizeof(ident));
   ident._11 = ident._22 = ident._33 = ident._44 = 1.0f;
   g_step = "ff_state";
   {
      HRESULT s1 = dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
      HRESULT s2 = SUCCEEDED(s1) ? dev->lpVtbl->SetRenderState(dev, D3DRS_FOGCOLOR, FF_FOG_COLOR) : s1;
      HRESULT s3 = SUCCEEDED(s2) ? dev->lpVtbl->SetRenderState(dev, D3DRS_FOGSTART, ff_f2d(FF_FOG_START)) : s2;
      HRESULT s4 = SUCCEEDED(s3) ? dev->lpVtbl->SetRenderState(dev, D3DRS_FOGEND, ff_f2d(FF_FOG_END)) : s3;
      HRESULT s5 = SUCCEEDED(s4) ? dev->lpVtbl->SetRenderState(dev, D3DRS_FOGVERTEXMODE, D3DFOG_LINEAR) : s4;
      HRESULT s6 = SUCCEEDED(s5) ? dev->lpVtbl->SetRenderState(dev, D3DRS_FOGTABLEMODE, D3DFOG_LINEAR) : s5;
      HRESULT s7 = SUCCEEDED(s6) ? dev->lpVtbl->SetLight(dev, 0, &light) : s6;
      HRESULT s8 = SUCCEEDED(s7) ? dev->lpVtbl->SetFVF(dev, FF_FVF) : s7;
      HRESULT s9 = SUCCEEDED(s8) ? dev->lpVtbl->SetTransform(dev, D3DTS_WORLD, &ident) : s8;
      HRESULT s10 = SUCCEEDED(s9) ? dev->lpVtbl->SetTransform(dev, D3DTS_VIEW, &ident) : s9;
      HRESULT s11 = SUCCEEDED(s10) ? dev->lpVtbl->SetTransform(dev, D3DTS_PROJECTION, &ident) : s10;
      printf("  ff: Cull/FogColor/FogStart/FogEnd/FogVertex/FogTable/SetLight/SetFVF/World/View/Proj = "
             "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
             (unsigned long)s1, (unsigned long)s2, (unsigned long)s3, (unsigned long)s4, (unsigned long)s5,
             (unsigned long)s6, (unsigned long)s7, (unsigned long)s8, (unsigned long)s9, (unsigned long)s10,
             (unsigned long)s11);
      state_ok = SUCCEEDED(s11);
   }
   test_result(state_ok, "ff_state");
   if (!state_ok) {
      test_skip("ff_draw1");
      test_skip("ff_read1");
      test_skip("ff_draw2");
      test_skip("ff_read2");
      test_skip("ff_draw3");
      test_skip("ff_read3");
      test_skip("ff_draw4");
      test_skip("ff_read4");
      goto cleanup;
   }

   for (i = 0; i < 4; i++) {
      float verts[3][9]; /* x,y,z, nx,ny,nz, diffuse(DWORD 位型), u,v */
      int v;
      snprintf(draw_nm, sizeof(draw_nm), "ff_draw%d", i + 1);
      snprintf(read_nm, sizeof(read_nm), "ff_read%d", i + 1);
      if (g_ff_phases[i].tex && !tex_ok) {
         /* 纹理没建成，纹理相无从谈起：依赖 ff_texobj，打 SKIP */
         test_skip(draw_nm);
         test_skip(read_nm);
         continue;
      }
      for (v = 0; v < 3; v++) {
         verts[v][0] = g_ff_pos[v][0];
         verts[v][1] = g_ff_pos[v][1];
         verts[v][2] = g_ff_pos[v][2];
         verts[v][3] = 0.0f;
         verts[v][4] = 0.0f;
         verts[v][5] = -1.0f; /* 法线朝相机（-z），N·L = 1 */
         memcpy(&verts[v][6], &g_ff_phases[i].color, sizeof(DWORD));
         verts[v][7] = g_ff_uv[v][0];
         verts[v][8] = g_ff_uv[v][1];
      }

      g_step = "ff_draw";
      {
         HRESULT h1 = dev->lpVtbl->BeginScene(dev);
         HRESULT h2 = SUCCEEDED(h1) ? dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0)
                                    : h1;
         /* 光照：本相开就开灯，不开就关（LIGHTING 与灯使能一起切）；不叠加前一相 */
         HRESULT h3 = SUCCEEDED(h2) ? dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, g_ff_phases[i].light) : h2;
         HRESULT h4 = SUCCEEDED(h3) ? dev->lpVtbl->LightEnable(dev, 0, g_ff_phases[i].light) : h3;
         HRESULT h5 = SUCCEEDED(h4) ? dev->lpVtbl->SetRenderState(dev, D3DRS_FOGENABLE, g_ff_phases[i].fog) : h4;
         /* 纹理阶段：纹理相两级 MODULATE 相乘；其余相阶段 0 直接取顶点色、阶段 1 关 */
         HRESULT h6 = SUCCEEDED(h5)
                         ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP,
                                                             g_ff_phases[i].tex ? D3DTOP_MODULATE
                                                                                : D3DTOP_SELECTARG1)
                         : h5;
         HRESULT h7 = SUCCEEDED(h6)
                         ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1,
                                                             g_ff_phases[i].tex ? D3DTA_TEXTURE : D3DTA_DIFFUSE)
                         : h6;
         HRESULT h8 = SUCCEEDED(h7)
                         ? dev->lpVtbl->SetTextureStageState(dev, 1, D3DTSS_COLOROP,
                                                             g_ff_phases[i].tex ? D3DTOP_MODULATE
                                                                                : D3DTOP_DISABLE)
                         : h7;
         /* SetTexture 的形参是基接口 IDirect3DBaseTexture9*，C 模式下显式上行转换 */
         HRESULT h9 = SUCCEEDED(h8)
                         ? dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)(g_ff_phases[i].tex ? tex0 : NULL))
                         : h8;
         HRESULT h10 = SUCCEEDED(h9)
                          ? dev->lpVtbl->SetTexture(dev, 1, (IDirect3DBaseTexture9 *)(g_ff_phases[i].tex ? tex1 : NULL))
                          : h9;
         HRESULT h11 = SUCCEEDED(h10)
                          ? dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 9 * sizeof(float))
                          : h10;
         HRESULT h12 = SUCCEEDED(h11) ? dev->lpVtbl->EndScene(dev) : h11;
         HRESULT h13 = SUCCEEDED(h12) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : h12;
         printf("  ff[%d] %s color=0x%08lx light=%d fog=%d tex=%d: Begin/Clear/Lighting/LightEnable/FogEnable/"
                "Op0/Arg0/Op1/Tex0/Tex1/Draw/End/Present = 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx "
                "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
                i, g_ff_phases[i].name, g_ff_phases[i].color, g_ff_phases[i].light, g_ff_phases[i].fog,
                g_ff_phases[i].tex, (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4,
                (unsigned long)h5, (unsigned long)h6, (unsigned long)h7, (unsigned long)h8, (unsigned long)h9,
                (unsigned long)h10, (unsigned long)h11, (unsigned long)h12, (unsigned long)h13);
         test_hr(SUCCEEDED(h13), draw_nm, h13);
      }

      /* 防闪烁：每幅画面保持约 1.1 秒（至少 1 秒），期间没有别的变化；Linkr 截图在这 1.1 秒里做 */
      g_step = "ff_hold";
      pump_for_ms(TRI_HOLD_MS);

      g_step = "ff_read";
      {
         unsigned long got_in = 0, got_out = 0;
         HRESULT last = E_FAIL;
         int got = ff_read_two_points(dev, &got_in, &got_out, &last);
         int match = got && got_in == g_ff_phases[i].want && got_out == TRI_BG;
         printf("  ff_read[%d] %s: in=(%d,%d) got=0x%08lx want=0x%08lx out=(%d,%d) got=0x%08lx want=0x%08lx "
                "match=%s\n",
                i, g_ff_phases[i].name, TRI_IN_X, TRI_IN_Y, got_in, g_ff_phases[i].want, TRI_OUT_X, TRI_OUT_Y,
                got_out, TRI_BG, match ? "yes" : "no");
         if (!match && !got)
            printf("  ff_read[%d]: API failure hr=0x%08lx\n", i, (unsigned long)last);
         test_result(match, read_nm);
      }
   }

   /* $FF 记录：四幅都画完再扫，UMD 该写的行这时都已写进日志 */
   g_step = "ff_umdlog";
   report_umd_ff_log();

cleanup:
   /* 先隐藏再释放设备，窗口不会在销毁瞬间闪回别的颜色（-clear 同款顺序） */
   if (w)
      ShowWindow(w, SW_HIDE);
   if (tex0)
      tex0->lpVtbl->Release(tex0);
   if (tex1)
      tex1->lpVtbl->Release(tex1);
   if (dev)
      dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -states：Alpha 测试、用户裁剪面、点精灵、sRGB 写入，加十七项扩展相 ------------------------------
 * 前四相不给着色器，固定功能画；多渲染目标相用 ps_2_0、顶点纹理相用 vs_3_0，其余扩展相仍是固定功能。
 * 二十一相各一幅静止画面，每幅 Present 后保持约 1.1 秒并读回比对。
 * 前四相每相把五个状态都显式设全：四个开关（ALPHATESTENABLE、CLIPPLANEENABLE、POINTSPRITEENABLE、
 * SRGBWRITEENABLE）被测项置 1、其余置 0，LIGHTING 一律关（D3D9 缺省开光照，FVF 没有法线时几何全黑，
 * 常见问题；-ff 同款处理），互不叠加。扩展相进场先 st_reset_states 复位共享状态，再显式开本相测的项。
 *
 * alpha、clip 与 srgb 三相画 -tri 同一位置的三角形（未变换顶点 XYZ|DIFFUSE + 单位矩阵，位置复用
 * g_ff_pos）；point 相画一个 XYZRHW 变换顶点的点，POINTSIZE 直接是屏幕像素，不做深度缩放。
 *
 * 各相的取值与判定依据：
 *   alpha 顶点 Alpha 顶点 255、底边 0（RGB 全绿），像素 Alpha 经阶段 0 直通（ALPHAOP=SELECTARG1、
 *         ALPHAARG1=DIFFUSE）后进 Alpha 测试（GREATEREQUAL、ALPHAREF=128）。内点 (128,100) 插值
 *         Alpha = 255*80/104 = 196 保留，内点 (128,170) = 255*10/104 = 24.5 被拒；边界在 y=128.3，
 *         两点离边界 28 与 42 像素，8 位量化不影响判定。两点都在三角形内：Alpha 测试不生效时
 *         两点同色，读回立刻分不出来。
 *   clip   用户裁剪面 (1,0,0,0)：D3D9 保留点积 >= 0 的一侧、裁掉 < 0 的一侧；单位变换下点积就是
 *         NDC x。内点 (160,165) NDC x=+0.254 保留，内点 (96,165) x=-0.246 被裁；两点都在三角形内，
 *         离裁剪边界约 31 像素、离斜边约 14 像素。裁剪面不生效时两点同色。
 *   point  XYZRHW 顶点在 (128,128)，POINTSIZE=64：点占像素 [96,160) 见方，象限边界在 128。
 *         POINTSPRITEENABLE 让纹理坐标横跨整点生成 (0,0)->(1,1)，最近采样下 (112,112)/(144,112)/
 *         (112,144)/(144,144) 四点各取一个纹素（红/绿/蓝/品红）；四点离象限边界与点边都 16 像素。
 *         点尺寸不生效则四点全为底色，坐标生成不生效则四点同色（顶点 UV (0,0) 的红）。
 *   srgb   顶点绿通道 64/255（线性），SRGBWRITEENABLE=1 写回时按 D3D9 规范曲线
 *         1.055*x^(1/2.4)-0.055 编码：0.25098 -> 0.53807 -> 8 位 137.21，取整与截断都落 137。
 *         sRGB 写入不生效时读回 64，立刻分出来。Clear 不经这条转换，底色仍是 64。
 *         D3D9 没有 sRGB 写入的能力位，格式支持经 CheckDeviceFormat 查 D3DUSAGE_QUERY_SRGBWRITE
 *         （开头的信息行打印，不是判据）。
 * 扩展相（共十七项）：cull、fill、pointfill、depthbias、stencil2、blend、writemask、mrt、border、
 *   aniso、mipbias、srgbread、vertextex、wrap、usew、biasmax、dualsrc。每相的取值与判定依据写在
 *   g_st_phases 上面的读回点表与 run_states 里各相的分支注释里。画面都只占屏幕中央的标准三角形或
 *   几个点（点精灵的 64x64 方块除外），没有整屏换色。
 */

/* -states 的读回点：像素坐标与期望 24 位拼包值（B | G<<8 | R<<16；Alpha 不查） */
typedef struct {
   int x, y;
   unsigned long want;
} st_pt;

/* 四相的读回点与期望值（固定取值，失败时对账用） */
static const st_pt g_st_alpha_pts[2] = { { 128, 100, 0x0000FF00ul }, /* Alpha 196 >= 128：画，读回绿 */
                                         { 128, 170, TRI_BG } };     /* Alpha 24.5 < 128：拒，读回底色 */
static const st_pt g_st_clip_pts[2] = { { 160, 165, 0x0000FF00ul },  /* NDC x=+0.254：保留 */
                                        { 96, 165, TRI_BG } };       /* NDC x=-0.246：裁掉 */
static const st_pt g_st_point_pts[4] = { { 112, 112, 0x00FF0000ul }, /* 左上象限 -> 纹素 (0,0) 红 */
                                         { 144, 112, 0x0000FF00ul }, /* 右上 -> 纹素 (1,0) 绿 */
                                         { 112, 144, 0x000000FFul }, /* 左下 -> 纹素 (0,1) 蓝 */
                                         { 144, 144, 0x00FF00FFul } }; /* 右下 -> 纹素 (1,1) 品红 */
static const st_pt g_st_srgb_pts[2] = { { 128, 145, 0x00008900ul },  /* 线性 64 -> sRGB 137（绿） */
                                        { 24, 40, TRI_BG } };        /* Clear 不经转换，底色不变 */

/* 三角形三顶点的 D3DCOLOR（AARRGGBB，顺序同 g_ff_pos：左下、右下、顶点）：
   alpha 相顶点 Alpha 255、底边 0（RGB 全绿），其余相全顶点同色；point 相不用三角形 */
static const DWORD g_st_tri_colors[4][3] = {
   { 0x0000FF00ul, 0x0000FF00ul, 0xFF00FF00ul }, /* alpha */
   { 0xFF00FF00ul, 0xFF00FF00ul, 0xFF00FF00ul }, /* clip */
   { 0x00000000ul, 0x00000000ul, 0x00000000ul }, /* point（不用） */
   { 0xFF004000ul, 0xFF004000ul, 0xFF004000ul }, /* srgb：绿通道 64（线性） */
};

/* 扩展相的读回点与期望值。点的期望值都是 24 位拼包 0x00RRGGBB，取值推导见各相注释。 */
static const st_pt g_st_cull_pts[2] = { { 128, 145, 0x0000FF00ul }, /* 逆时针三角形：CULL_CW 保留 */
                                        { 192, 145, 0x000000FFul } }; /* 顺时针三角形：被剔掉，露出底下的蓝 */
static const st_pt g_st_fill_pts[2] = { { 128, 145, TRI_BG },       /* 线框：三角形内部只有底色 */
                                        { 128, 180, 0x0000FF00ul } }; /* 底边横线穿过该像素中心（见下） */

/* 线框相的三角形：左右两个顶点与 g_ff_pos 相同，底边从 y=180.5 挪到 y=180.0。
   D3D9 的像素中心在整数屏幕坐标（像素 (x,y) 的中心是 (x,y)），g_ff_pos 的 .5 坐标正好落在两行像素
   的分界上：实心三角形由左上规则定归属，读点离边很远，没有歧义；线却正压在 180 行与 181 行的分界
   上，亮哪一行取决于实现对菱形顶角或线矩形边沿的归属（电脑上 WARP 与 NVIDIA 亮 180 行，开发板上
   180 行是底色）。底边放在 y=180.0 上，线穿过 180 行像素中心，菱形退出规则与矩形线规则都必亮这一行。 */
static const float g_st_fill_pos[3][3] = {
   { (72.5f - 128.0f) / 128.0f, 1.0f - 180.0f / 128.0f, 0.5f },
   { (184.5f - 128.0f) / 128.0f, 1.0f - 180.0f / 128.0f, 0.5f },
   { (128.5f - 128.0f) / 128.0f, 1.0f - 76.5f / 128.0f, 0.5f },
};

/* 线框相的诊断列：x=128 上 176～184 行逐行读回，打一行记录（不是判据），用来分清线没画、画偏一行
   还是只差取样点 */
#define ST_FILL_DIAG_Y0 176
#define ST_FILL_DIAG_N 9
static const st_pt g_st_point_fill_pts[2] = { { 128, 145, TRI_BG },       /* 点填充：内部只有底色 */
                                              { 128, 76, 0x0000FF00ul } }; /* 顶点处有 1 像素的点 */
static const st_pt g_st_bias_pts[2] = { { 128, 145, 0x0000FF00ul }, /* 负深度偏移让后画的绿盖过红 */
                                        { 24, 40, TRI_BG } };
static const st_pt g_st_sten_pts[2] = { { 48, 200, TRI_BG },        /* 逆时针面走 CCW 状态：KEEP */
                                        { 208, 200, 0x0000FF00ul } }; /* 顺时针面走 CW 状态：INVERT */
static const st_pt g_st_blend_pts[1] = { { 128, 145, 0x008C4600ul } }; /* 200-60, 150-80, 0 */
static const st_pt g_st_wmask_pts[1] = { { 128, 145, 0x00804040ul } }; /* 只写红通道 128，绿蓝留底色 64 */
static const st_pt g_st_mrt_pts[1] = { { 128, 145, 0x0000FF00ul } };  /* RT0：oC0 绿 */
static const st_pt g_st_mrt1_pt[1] = { { 128, 145, 0x000000FFul } };  /* RT1：oC1 蓝 */
static const st_pt g_st_border_pts[1] = { { 128, 145, 0x00FFFF00ul } }; /* 边框色黄（不是四个纹素色） */
static const st_pt g_st_aniso_pts[1] = { { 128, 145, 0x00FFFF00ul } };  /* 4x4 各向异性采样：黄 */
static const st_pt g_st_mip_pts[1] = { { 128, 145, 0x000000FFul } };    /* 正 mip 偏移选 2 级蓝 */
static const st_pt g_st_srgbtex_pts[1] = { { 128, 145, 0x00004000ul } }; /* 137 经 sRGB 解码到 64 */
static const st_pt g_st_vtex_pts[1] = { { 128, 145, 0x00FFFF00ul } };    /* 顶点采样到的黄 */

/* 坐标环绕相的几何（屏幕像素）：两个三角形的左边都在 x=64，右顶点在 x=192；上面一个占 y 40～120，
   下面一个占 y 136～216。左边两个顶点 u=0.8，右顶点 u=0.2，v 恒 0.5。4x1 纹理四列依次红、绿、蓝、黄，
   最近采样、ADDRESSU=WRAP，每列占 u 的 0.25。
   - 环绕生效（WRAP0 的 u 分量）：插值走最短路径，u 从 0.8 经 1.0 到 1.2。x=96（宽度的 1/4）处 u=0.9，
     落在黄列 [0.75,1)；x=160（宽度的 3/4）处 u=1.1，寻址回绕到 0.1，落在红列 [0,0.25)。
   - 环绕不生效：u 从 0.8 降到 0.2，x=96 处 u=0.65 是蓝，x=160 处 u=0.35 是绿。
   两个读点离列边界（u=1.0，x=128）各 32 像素；x=160 处三角形高 20 像素，读点在中线上。 */
#define ST_WRAP_XL 64.0f
#define ST_WRAP_XR 192.0f
#define ST_WRAP_Y0 40.0f  /* 上面三角形的顶边；下面一个再加 ST_WRAP_DY */
#define ST_WRAP_H 80.0f
#define ST_WRAP_DY 96.0f
static const st_pt g_st_wrap_pts[4] = { { 96, 80, 0x00FFFF00ul },    /* 已变换顶点的三角形：u=0.9 黄 */
                                        { 160, 80, 0x00FF0000ul },   /* u=1.1 回绕成 0.1：红 */
                                        { 96, 176, 0x00FFFF00ul },   /* 着色器的三角形：与前一项相同 */
                                        { 160, 176, 0x00FF0000ul } };
static const st_pt g_st_usew_pts[2] = { { 128, 145, 0x00FF0000ul }, /* 近的红挡住后画的远的绿 */
                                        { 24, 40, TRI_BG } };
/* 双源混合：结果 = oC0 × ONE + 底色 × oC1 = (40,80,0) + 128 × (0.25,0.5,1.0) = (72,144,128)。
   各项都是整数，没有取整歧义。SRCCOLOR2 被当成 ONE 时是 (168,208,128)，被当成 ZERO 时是 (40,80,0)。
   期望值按 D3D9Ex 对 D3DBLEND_SRCCOLOR2 的定义（因子取像素着色器第 1 个输出颜色）计算；电脑上的
   NVIDIA 驱动不报这个能力位，本相在那里记 SKIP，不提供对照（忽略能力位强行绘制时读回 (40,80,0)，
   电脑实测）。 */
static const st_pt g_st_dual_pts[2] = { { 128, 145, 0x00489080ul }, { 24, 40, TRI_BG } };
/* 超大深度偏移相：DEPTHBIAS=-1000 经 D3D9On12 换算成 D3D12 的 DepthBias=INT_MIN（开发板实测）。
   按 D3D11 功能规范 15.10 与 17.10，偏移后的深度钳制到视口深度范围，绿照样盖过红。
   右侧蓝三角是同一场景里先画的对照：(128,145) 读回底色时，蓝在说明只有红被丢掉，蓝也没了
   说明整个渲染过程的结果没有写出。 */
static const st_pt g_st_biasmax_pts[3] = { { 128, 145, 0x0000FF00ul },
                                           { 192, 145, 0x000000FFul },
                                           { 24, 40, TRI_BG } };

#define ST_PHASE_COUNT 21
#define ST_PHASE_WRAP 17
#define ST_PHASE_USEW 18
#define ST_PHASE_BIASMAX 19
/* 双源混合相必须排在最后：-9on12 下它的管线状态被 D3D12 运行时拒绝之后，D3D9On12 在同一设备上
   之后的绘制都不再出结果（电脑上 NVIDIA 的 D3D12 驱动实测：排在它之后的相读回只有底色）。 */
#define ST_PHASE_DUALSRC 20

static const struct {
   const char *name; /* 相名：打进日志行 */
   const st_pt *pts; /* 读回点表 */
   int npts;
} g_st_phases[ST_PHASE_COUNT] = {
   { "alpha", g_st_alpha_pts, 2 },
   { "clip", g_st_clip_pts, 2 },
   { "point", g_st_point_pts, 4 },
   { "srgb", g_st_srgb_pts, 2 },
   { "cull", g_st_cull_pts, 2 },
   { "fill", g_st_fill_pts, 2 },
   { "pointfill", g_st_point_fill_pts, 2 },
   { "depthbias", g_st_bias_pts, 2 },
   { "stencil2", g_st_sten_pts, 2 },
   { "blend", g_st_blend_pts, 1 },
   { "writemask", g_st_wmask_pts, 1 },
   { "mrt", g_st_mrt_pts, 1 },
   { "border", g_st_border_pts, 1 },
   { "aniso", g_st_aniso_pts, 1 },
   { "mipbias", g_st_mip_pts, 1 },
   { "srgbread", g_st_srgbtex_pts, 1 },
   { "vertextex", g_st_vtex_pts, 1 },
   { "wrap", g_st_wrap_pts, 4 },
   { "usew", g_st_usew_pts, 2 },
   { "biasmax", g_st_biasmax_pts, 3 },
   { "dualsrc", g_st_dual_pts, 2 },
};

/* 建 w×h、单级的 A8R8G8B8 纹理，逐纹素给色：rgb 按行优先排（行是 v、列是 u），每项是 R,G,B。
   上传走与 -ff 相同的 SYSTEMMEM 锁内存填色 + UpdateTexture 拷进 DEFAULT（D3D9On12 建 MANAGED 纹理
   失败，见 -ff 一节）。每步返回码打在一行里；tag 是日志前缀（-states 是 "st"，-ff2 的纹理变换相是 "ff2"），
   what 是行里的纹理说明。返回 1 = 建成并填好。 */
static int
st_make_texels(IDirect3DDevice9Ex *dev, unsigned w, unsigned h, const unsigned char (*rgb)[3], const char *tag,
               const char *what, IDirect3DTexture9 **out)
{
   IDirect3DTexture9 *sys = NULL;
   D3DLOCKED_RECT lr;
   HRESULT h1, h2, h3, h4, h5;
   unsigned y, x;
   *out = NULL;
   h1 = dev->lpVtbl->CreateTexture(dev, w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
   h2 = SUCCEEDED(h1) ? sys->lpVtbl->LockRect(sys, 0, &lr, NULL, 0) : h1;
   h3 = h2;
   if (SUCCEEDED(h2)) {
      /* A8R8G8B8 小端内存字节序是 B,G,R,A；行距按 Pitch，不假设紧排 */
      for (y = 0; y < h; y++) {
         unsigned char *row = (unsigned char *)lr.pBits + (size_t)y * (size_t)lr.Pitch;
         for (x = 0; x < w; x++) {
            const unsigned char *c = rgb[y * w + x];
            row[x * 4 + 0] = c[2];
            row[x * 4 + 1] = c[1];
            row[x * 4 + 2] = c[0];
            row[x * 4 + 3] = 0xFF;
         }
      }
      h3 = sys->lpVtbl->UnlockRect(sys, 0);
   }
   h4 = SUCCEEDED(h3) ? dev->lpVtbl->CreateTexture(dev, w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, out, NULL)
                      : h3;
   h5 = SUCCEEDED(h4) ? dev->lpVtbl->UpdateTexture(dev, (IDirect3DBaseTexture9 *)sys, (IDirect3DBaseTexture9 *)(*out))
                      : h4;
   printf("  %s: texture %ux%u %s SysMem create/lock/unlock + Default create/update = "
          "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
          tag, w, h, what, (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4,
          (unsigned long)h5);
   if (sys)
      sys->lpVtbl->Release(sys);
   if (FAILED(h5) && *out) {
      (*out)->lpVtbl->Release(*out);
      *out = NULL;
   }
   return SUCCEEDED(h5) && *out != NULL;
}

/* -states 点精灵相与采样边框相、-ff2 纹理变换相的 2x2 四色纹理：纹素 (0,0) 红、(1,0) 绿、(0,1) 蓝、
   (1,1) 品红。 */
static int
st_make_texture(IDirect3DDevice9Ex *dev, const char *tag, IDirect3DTexture9 **out)
{
   static const unsigned char texel[4][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 0, 255 } };
   return st_make_texels(dev, 2, 2, texel, tag, "four-color", out);
}

/* 从一个渲染目标表面读回若干点的 24 位拼包值（B | G<<8 | R<<16；Alpha 不查）。多渲染目标相用
   它读第 1 个渲染目标，其余相读后备缓冲。返回 1 = 全部取到；0 = API 或格式失败（原因已在行内
   打出，*last_hr 带最后一个返回码）。 */
static int
st_read_surface_points(IDirect3DDevice9Ex *dev, IDirect3DSurface9 *surf, const st_pt *pts, int npts,
                       unsigned long *got, HRESULT *last_hr)
{
   IDirect3DSurface9 *mem = NULL;
   D3DSURFACE_DESC rtd;
   HRESULT h1, h2, h3;
   int ok = 0, k;
   for (k = 0; k < npts; k++)
      got[k] = 0;
   *last_hr = E_FAIL;
   memset(&rtd, 0, sizeof(rtd));
   h1 = surf ? surf->lpVtbl->GetDesc(surf, &rtd) : E_POINTER;
   h2 = SUCCEEDED(h1)
           ? dev->lpVtbl->CreateOffscreenPlainSurface(dev, rtd.Width, rtd.Height, rtd.Format, D3DPOOL_SYSTEMMEM,
                                                      &mem, NULL)
           : h1;
   h3 = SUCCEEDED(h2) ? dev->lpVtbl->GetRenderTargetData(dev, surf, mem) : h2;
   *last_hr = h3;
   if (SUCCEEDED(h3)) {
      if (rtd.Format != D3DFMT_X8R8G8B8 && rtd.Format != D3DFMT_A8R8G8B8) {
         printf("ERROR: readback: surface format 0x%08lx is neither X8R8G8B8 nor A8R8G8B8, "
                "pixel compare unsupported\n",
                (unsigned long)rtd.Format);
      } else {
         D3DLOCKED_RECT lr;
         HRESULT h4 = mem->lpVtbl->LockRect(mem, &lr, NULL, D3DLOCK_READONLY);
         if (SUCCEEDED(h4)) {
            for (k = 0; k < npts; k++) {
               const unsigned char *row = (const unsigned char *)lr.pBits + (size_t)pts[k].y * (size_t)lr.Pitch;
               /* X8R8G8B8/A8R8G8B8 小端内存字节序是 B,G,R,X；按字节拼，X/Alpha 位不查 */
               got[k] = (unsigned long)row[pts[k].x * 4] | ((unsigned long)row[pts[k].x * 4 + 1] << 8) |
                        ((unsigned long)row[pts[k].x * 4 + 2] << 16);
            }
            mem->lpVtbl->UnlockRect(mem);
            ok = 1;
         } else {
            *last_hr = h4;
         }
      }
   }
   if (mem)
      mem->lpVtbl->Release(mem);
   return ok;
}

/* -states 读回：读第 0 个渲染目标（后备缓冲）。 */
static int
st_read_points(IDirect3DDevice9Ex *dev, const st_pt *pts, int npts, unsigned long *got, HRESULT *last_hr)
{
   IDirect3DSurface9 *rt = NULL;
   HRESULT h = dev->lpVtbl->GetRenderTarget(dev, 0, &rt);
   int ok;
   if (FAILED(h) || !rt) {
      int k;
      for (k = 0; k < npts; k++)
         got[k] = 0;
      *last_hr = FAILED(h) ? h : E_POINTER;
      return 0;
   }
   ok = st_read_surface_points(dev, rt, pts, npts, got, last_hr);
   rt->lpVtbl->Release(rt);
   return ok;
}

/* ---- -states 扩展相的公共工具 ----------------------------------------------------------------
 * 扩展相复用 -states 的窗口、设备与各相的循环：每相一个静止画面，Present 后保持约 1.1 秒再读回。
 * 每相只开自己测的一项，进场先 st_reset_states 把共享状态复位（互不叠加）。 */

/* 返回码链：前一步成功才做下一步。step 记失败的调用名，打在该相的行里。宏里的 hr、step 在相内声明。 */
#define ST_TRY(name, call) do { if (SUCCEEDED(hr)) { step = (name); hr = (call); } } while (0)

/* 视口像素坐标到 NDC 的换算（与 g_ff_pos 同一约定：顶点放在像素中心，像素 px 的中心是 px+0.5）。
   顶点行是 x,y,z,diffuse 四个 float；颜色按 DWORD 位型放进 float 数组（-ff 同款）。 */
static void
st_vert_xy(float *out, float px, float py, float z, DWORD color)
{
   out[0] = (px + 0.5f - 128.0f) / 128.0f;
   out[1] = 1.0f - (py + 0.5f) / 128.0f;
   out[2] = z;
   memcpy(&out[3], &color, sizeof(DWORD));
}

/* 建 size×size、levels 级（每级单色，colors[level] 是 R,G,B）的 A8R8G8B8 纹理。SYSTEMMEM 逐级
   锁内存填色，UpdateTexture 一次拷进 DEFAULT（与 -ff/-tex 同一条上传路；D3D9On12 建 MANAGED
   纹理失败）。返回 1 = 建成并填好。 */
static int
st_make_solid_tex(IDirect3DDevice9Ex *dev, unsigned size, unsigned levels, const unsigned char (*colors)[3],
                  const char *tag, IDirect3DTexture9 **out)
{
   IDirect3DTexture9 *sys = NULL;
   HRESULT h1, h2, h3;
   unsigned lvl;
   *out = NULL;
   h1 = dev->lpVtbl->CreateTexture(dev, size, size, levels, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &sys, NULL);
   h2 = h1;
   for (lvl = 0; lvl < levels && SUCCEEDED(h2); lvl++) {
      D3DLOCKED_RECT lr;
      unsigned w = size >> lvl, x, y;
      h2 = sys->lpVtbl->LockRect(sys, lvl, &lr, NULL, 0);
      if (FAILED(h2))
         break;
      for (y = 0; y < w; y++) {
         unsigned char *row = (unsigned char *)lr.pBits + (size_t)y * (size_t)lr.Pitch;
         for (x = 0; x < w; x++) {
            /* A8R8G8B8 小端内存字节序是 B,G,R,A */
            row[x * 4 + 0] = colors[lvl][2];
            row[x * 4 + 1] = colors[lvl][1];
            row[x * 4 + 2] = colors[lvl][0];
            row[x * 4 + 3] = 0xFF;
         }
      }
      h2 = sys->lpVtbl->UnlockRect(sys, lvl);
   }
   h3 = SUCCEEDED(h2)
           ? dev->lpVtbl->CreateTexture(dev, size, size, levels, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, out, NULL)
           : h2;
   if (SUCCEEDED(h3))
      h3 = dev->lpVtbl->UpdateTexture(dev, (IDirect3DBaseTexture9 *)sys, (IDirect3DBaseTexture9 *)(*out));
   printf("  st: texture %s %ux%u levels=%u create/fill/update = 0x%08lx 0x%08lx 0x%08lx\n", tag, size, size,
          levels, (unsigned long)h1, (unsigned long)h2, (unsigned long)h3);
   if (sys)
      sys->lpVtbl->Release(sys);
   if (FAILED(h3) && *out) {
      (*out)->lpVtbl->Release(*out);
      *out = NULL;
   }
   return SUCCEEDED(h3) && *out != NULL;
}

/* 扩展相进场复位：各相只开自己测的项，前面相改过的状态不带进来。返回第一个失败的返回码。 */
static HRESULT
st_reset_states(IDirect3DDevice9Ex *dev)
{
   HRESULT hr = dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_FILLMODE, D3DFILL_SOLID);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_ZENABLE, FALSE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_ZWRITEENABLE, FALSE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILENABLE, FALSE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_TWOSIDEDSTENCILMODE, FALSE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_SEPARATEALPHABLENDENABLE, FALSE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_COLORWRITEENABLE, 0x0F);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_SRGBWRITEENABLE, FALSE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_DEPTHBIAS, 0);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_SLOPESCALEDEPTHBIAS, 0);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, FALSE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetPixelShader(dev, NULL);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetVertexShader(dev, NULL);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetVertexDeclaration(dev, NULL);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetTexture(dev, 0, NULL);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetTexture(dev, D3DVERTEXTEXTURESAMPLER0, NULL);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAXANISOTROPY, 1);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_BORDERCOLOR, 0);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MIPMAPLODBIAS, 0);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_SRGBTEXTURE, FALSE);
   return hr;
}

/* 多渲染目标相的像素着色器：ps_2_0，oC0 绿、oC1 蓝。源与编译命令（Windows SDK 10.0.26100 的 fxc）：
 *   struct PS_OUT { float4 c0 : COLOR0; float4 c1 : COLOR1; };
 *   PS_OUT PSMain() { PS_OUT o; o.c0 = float4(0,1,0,1); o.c1 = float4(0,0,1,1); return o; }
 *   fxc /nologo /T ps_2_0 /E PSMain /Fh st_mrt.h st_mrt.hlsl
 * 反汇编：def c0,0,1,0,1; mov oC0,c0; mov r0,c0.zxyw; mov oC1,r0。 */
static const DWORD g_st_ps_mrt[] = {
   0xffff0200, 0x0014fffe, 0x42415443, 0x0000001c, 0x00000023, 0xffff0200, 0x00000000, 0x00000000, 0x00000100,
   0x0000001c, 0x325f7370, 0x4d00305f, 0x6f726369, 0x74666f73, 0x29522820, 0x534c4820, 0x6853204c, 0x72656461,
   0x6d6f4320, 0x656c6970, 0x30312072, 0xab00312e, 0x05000051, 0xa00f0000, 0x00000000, 0x3f800000, 0x00000000,
   0x3f800000, 0x02000001, 0x800f0800, 0xa0e40000, 0x02000001, 0x800f0000, 0xa0d20000, 0x02000001, 0x800f0801,
   0x80e40000, 0x0000ffff,
};

/* 顶点纹理相的顶点着色器：vs_3_0，从顶点采样器 s0（D3DVERTEXTEXTURESAMPLER0）用 texldl 取
 * (0.5,0.5) 的纹素，输出到 oD0；位置直通。源与编译命令：
 *   sampler2D vsamp : register(s0);
 *   struct VS_OUT { float4 pos : POSITION; float4 color : COLOR0; };
 *   VS_OUT VSMain(float4 pos : POSITION) { VS_OUT o; o.pos = pos;
 *       o.color = tex2Dlod(vsamp, float4(0.5, 0.5, 0.0, 0.0)); return o; }
 *   fxc /nologo /T vs_3_0 /E VSMain /Fh st_vtex.h st_vtex.hlsl
 * 反汇编：def c0,0.5,0,0,0; dcl_position v0; dcl_2d s0; dcl_position o0; dcl_color o1;
 *         texldl o1, c0.xxyy, s0; mov o0, v0。o1 是 oD0。 */
static const DWORD g_st_vs_vtex[] = {
   0xfffe0300, 0x001ffffe, 0x42415443, 0x0000001c, 0x0000004f, 0xfffe0300, 0x00000001, 0x0000001c, 0x00000100,
   0x00000048, 0x00000030, 0x00000003, 0x00020001, 0x00000038, 0x00000000, 0x6d617376, 0xabab0070, 0x000c0004,
   0x00010001, 0x00000001, 0x00000000, 0x335f7376, 0x4d00305f, 0x6f726369, 0x74666f73, 0x29522820, 0x534c4820,
   0x6853204c, 0x72656461, 0x6d6f4320, 0x656c6970, 0x30312072, 0xab00312e, 0x05000051, 0xa00f0000, 0x3f000000,
   0x00000000, 0x00000000, 0x00000000, 0x0200001f, 0x80000000, 0x900f0000, 0x0200001f, 0x90000000, 0xa00f0800,
   0x0200001f, 0x80000000, 0xe00f0000, 0x0200001f, 0x8000000a, 0xe00f0001, 0x0300005f, 0xe00f0001, 0xa0500000,
   0xa0e40800, 0x02000001, 0xe00f0000, 0x90e40000, 0x0000ffff,
};

/* 顶点纹理相的顶点声明：只要 POSITION（着色器用常量 UV 采样）。 */
static const D3DVERTEXELEMENT9 g_st_vtex_decl[] = {
   { 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
   D3DDECL_END()
};

/* 坐标环绕相的着色器：vs_2_0 把位置与第 0 组纹理坐标直通，ps_2_0 用 t0 采样 s0。源与编译命令
 * （Windows SDK 10.0.26100 的 fxc）：
 *   sampler2D samp : register(s0);
 *   struct VS_OUT { float4 pos : POSITION; float2 uv : TEXCOORD0; };
 *   VS_OUT VSMain(float4 pos : POSITION, float2 uv : TEXCOORD0) { VS_OUT o; o.pos = pos; o.uv = uv; return o; }
 *   float4 PSMain(float2 uv : TEXCOORD0) : COLOR0 { return tex2D(samp, uv); }
 *   fxc /nologo /T vs_2_0 /E VSMain /Fh st_wrap_vs.h st_wrap.hlsl
 *   fxc /nologo /T ps_2_0 /E PSMain /Fh st_wrap_ps.h st_wrap.hlsl
 * 反汇编：vs：dcl_position v0; dcl_texcoord v1; mov oPos,v0; mov oT0.xy,v1。
 *         ps：dcl t0.xy; dcl_2d s0; texld r0,t0,s0; mov oC0,r0。 */
static const DWORD g_st_vs_wrap[] = {
   0xfffe0200, 0x0014fffe, 0x42415443, 0x0000001c, 0x00000023, 0xfffe0200, 0x00000000, 0x00000000, 0x00000100,
   0x0000001c, 0x325f7376, 0x4d00305f, 0x6f726369, 0x74666f73, 0x29522820, 0x534c4820, 0x6853204c, 0x72656461,
   0x6d6f4320, 0x656c6970, 0x30312072, 0xab00312e, 0x0200001f, 0x80000000, 0x900f0000, 0x0200001f, 0x80000005,
   0x900f0001, 0x02000001, 0xc00f0000, 0x90e40000, 0x02000001, 0xe0030000, 0x90e40001, 0x0000ffff,
};
static const DWORD g_st_ps_wrap[] = {
   0xffff0200, 0x001ffffe, 0x42415443, 0x0000001c, 0x0000004f, 0xffff0200, 0x00000001, 0x0000001c, 0x00000100,
   0x00000048, 0x00000030, 0x00000003, 0x00020001, 0x00000038, 0x00000000, 0x706d6173, 0xababab00, 0x000c0004,
   0x00010001, 0x00000001, 0x00000000, 0x325f7370, 0x4d00305f, 0x6f726369, 0x74666f73, 0x29522820, 0x534c4820,
   0x6853204c, 0x72656461, 0x6d6f4320, 0x656c6970, 0x30312072, 0xab00312e, 0x0200001f, 0x80000000, 0xb0030000,
   0x0200001f, 0x90000000, 0xa00f0800, 0x03000042, 0x800f0000, 0xb0e40000, 0xa0e40800, 0x02000001, 0x800f0800,
   0x80e40000, 0x0000ffff,
};

/* 双源混合相的像素着色器：ps_2_0，oC0 = (40/255, 80/255, 0, 1)，oC1 = (0.25, 0.5, 1, 1)。源与编译命令：
 *   struct PS_OUT { float4 c0 : COLOR0; float4 c1 : COLOR1; };
 *   PS_OUT PSMain() { PS_OUT o; o.c0 = float4(40.0 / 255.0, 80.0 / 255.0, 0, 1);
 *       o.c1 = float4(0.25, 0.5, 1, 1); return o; }
 *   fxc /nologo /T ps_2_0 /E PSMain /Fh st_dual.h st_dual.hlsl
 * 反汇编：def c0,0.156862751,0.313725501,0,1; def c1,0.25,0.5,1,1; mov oC0,c0; mov oC1,c1。 */
static const DWORD g_st_ps_dual[] = {
   0xffff0200, 0x0014fffe, 0x42415443, 0x0000001c, 0x00000023, 0xffff0200, 0x00000000, 0x00000000, 0x00000100,
   0x0000001c, 0x325f7370, 0x4d00305f, 0x6f726369, 0x74666f73, 0x29522820, 0x534c4820, 0x6853204c, 0x72656461,
   0x6d6f4320, 0x656c6970, 0x30312072, 0xab00312e, 0x05000051, 0xa00f0000, 0x3e20a0a1, 0x3ea0a0a1, 0x00000000,
   0x3f800000, 0x05000051, 0xa00f0001, 0x3e800000, 0x3f000000, 0x3f800000, 0x3f800000, 0x02000001, 0x800f0800,
   0xa0e40000, 0x02000001, 0x800f0801, 0xa0e40001, 0x0000ffff,
};

/* 从第 first 相（0 起）开始全部打 SKIP：前置判据没过时用。 */
static void
st_skip_phases(int first)
{
   char nm[16];
   int k;
   for (k = first; k < ST_PHASE_COUNT; k++) {
      snprintf(nm, sizeof(nm), "st_draw%d", k + 1);
      test_skip(nm);
      snprintf(nm, sizeof(nm), "st_read%d", k + 1);
      test_skip(nm);
   }
}

/* ---- -states：各相静止画面与读回 ------------------------------------------------------------------------- */
static void
run_states(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DTexture9 *tex = NULL;
   IDirect3DTexture9 *tex_yellow = NULL, *tex_srgb = NULL, *tex_mip = NULL;
   IDirect3DTexture9 *rt1_tex = NULL;
   IDirect3DSurface9 *rt1 = NULL, *ds = NULL;
   IDirect3DPixelShader9 *ps_mrt = NULL;
   IDirect3DVertexShader9 *vs_vtex = NULL;
   IDirect3DVertexDeclaration9 *decl_vtex = NULL;
   IDirect3DTexture9 *tex_wrap = NULL;
   IDirect3DVertexShader9 *vs_wrap = NULL;
   IDirect3DPixelShader9 *ps_wrap = NULL, *ps_dual = NULL;
   D3DFORMAT ds_fmt = D3DFMT_UNKNOWN;
   HRESULT hr = E_FAIL;
   int i, tex_ok, state_ok;
   int ext_ok, yellow_ok, srgb_ok, mip_ok, mrt_ok, ps_ok, vs_ok, decl_ok, ds_ok;
   int wrap_ok, dual_ok, dual_caps, bias_caps = 0, wbuf_caps = 0;
   int dual_rejected = 0; /* -9on12 下双源混合相被 D3D12 运行时拒绝（见该相的判定） */
   D3DMATRIX ident;
   D3DCAPS9 caps;
   float pv[7];  /* 点精灵相的顶点：XYZRHW + DIFFUSE + TEX1（DWORD 位型放进 float 数组，同 -ff） */
   float plane[4]; /* 用户裁剪面 (1,0,0,0)：保留 NDC x >= 0 */
   DWORD psize;  /* POINTSIZE 的浮点位型：64.0f */
   DWORD pv_white = 0xFFFFFFFFul;
   char draw_nm[16], read_nm[16];

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("st_window");
      test_skip("st_texobj");
      test_skip("st_extobj");
      test_skip("st_state");
      st_skip_phases(0);
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  states: %u adapters, running on adapter %u only\n", n, g_adapter);

   g_step = "st_window";
   w = make_states_window();
   if (!w) {
      printf("ERROR: CreateWindowExA for the visible window failed gle=%lu\n", (unsigned long)GetLastError());
   } else {
      D3DPRESENT_PARAMETERS pp;
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      /* COPY：Present 之后后备缓冲内容保留，GetRenderTargetData 读回才有定义（DISCARD 不保证） */
      pp.SwapEffect = D3DSWAPEFFECT_COPY;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_UNKNOWN; /* 窗口模式跟桌面格式 */
      pp.hDeviceWindow = w;
      hr = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev);
      printf("  adapter[%u]: CreateDeviceEx(HAL, copy, visible) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr, (void *)dev);
   }
   test_hr(SUCCEEDED(hr) && dev, "st_window", hr);
   if (!dev) {
      if (w) {
         ShowWindow(w, SW_HIDE);
         DestroyWindow(w);
      }
      test_skip("st_texobj");
      test_skip("st_extobj");
      test_skip("st_state");
      st_skip_phases(0);
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 三项相关支持的记录行（不是判据，板上判读用）：sRGB 写入按 X8R8G8B8 格式查
      D3DUSAGE_QUERY_SRGBWRITE（D3D9 没有总能力位），裁剪面条数与最大点尺寸看能力结构 */
   memset(&caps, 0, sizeof(caps));
   hr = d9->lpVtbl->GetDeviceCaps(d9, g_adapter, D3DDEVTYPE_HAL, &caps);
   {
      HRESULT hsrgb = SUCCEEDED(hr)
                         ? d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                         D3DUSAGE_QUERY_SRGBWRITE, D3DRTYPE_SURFACE,
                                                         D3DFMT_X8R8G8B8)
                         : hr;
      printf("  st: GetDeviceCaps(HAL) hr=0x%08lx max_user_clip_planes=%lu max_point_size=%.1f max_aniso=%lu "
             "num_rt=%lu stencil2=%d vertex_tex=%d srgb_write(X8R8G8B8) hr=0x%08lx (%s)\n",
             (unsigned long)hr, (unsigned long)caps.MaxUserClipPlanes, (double)caps.MaxPointSize,
             (unsigned long)caps.MaxAnisotropy, (unsigned long)caps.NumSimultaneousRTs,
             (int)(caps.StencilCaps & D3DSTENCILCAPS_TWOSIDED ? 1 : 0),
             (int)(caps.VertexTextureFilterCaps ? 1 : 0), (unsigned long)hsrgb,
             SUCCEEDED(hsrgb) ? "supported" : "unsupported");
      /* 深度偏移、W 缓冲与双源混合的能力位。三相各自只在对应能力位报了时运行，没报时记 SKIP
         并写原因：D3DRS_DEPTHBIAS 要 D3DPRASTERCAPS_DEPTHBIAS；D3DZB_USEW 要 D3DPRASTERCAPS_WBUFFER
         （D3D9On12 不报它，并把 ZENABLE 存进 1 位宽的位段，USEW=2 存成 0，深度测试被关掉）；
         SRCCOLOR2 要源、目的两个因子的能力位都报了 D3DPBLENDCAPS_SRCCOLOR2 */
      bias_caps = SUCCEEDED(hr) && (caps.RasterCaps & D3DPRASTERCAPS_DEPTHBIAS);
      wbuf_caps = SUCCEEDED(hr) && (caps.RasterCaps & D3DPRASTERCAPS_WBUFFER);
      dual_caps = SUCCEEDED(hr) && (caps.SrcBlendCaps & D3DPBLENDCAPS_SRCCOLOR2) &&
                  (caps.DestBlendCaps & D3DPBLENDCAPS_SRCCOLOR2);
      printf("  st: caps raster_depthbias=%d raster_wbuffer=%d src_blend_caps=0x%08lx dest_blend_caps=0x%08lx "
             "srccolor2=%d\n",
             bias_caps, wbuf_caps, (unsigned long)caps.SrcBlendCaps, (unsigned long)caps.DestBlendCaps, dual_caps);
   }

   g_step = "st_texobj";
   tex_ok = st_make_texture(dev, "st", &tex);
   test_result(tex_ok, "st_texobj");

   /* 扩展相的资源：深度模板、两张单色纹理、三级 mip 纹理、MRT 的第 2 个渲染目标、
      两个着色器与顶点声明。任一失败只让依赖它的相 SKIP；st_extobj 判一次。 */
   g_step = "st_extobj";
   {
      HRESULT e1, e2, e3, e4, e5, e6, e7, e8;
      D3DSURFACE_DESC bbd;
      IDirect3DSurface9 *bb0 = NULL;
      static const unsigned char yellow[1][3] = { { 255, 255, 0 } };
      static const unsigned char srgb137[1][3] = { { 0, 137, 0 } };
      static const unsigned char mip_colors[3][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 } };
      memset(&bbd, 0, sizeof(bbd));
      e1 = dev->lpVtbl->GetRenderTarget(dev, 0, &bb0);
      e2 = SUCCEEDED(e1) ? bb0->lpVtbl->GetDesc(bb0, &bbd) : e1;
      if (bb0)
         bb0->lpVtbl->Release(bb0);
      e3 = SUCCEEDED(e2) ? dev->lpVtbl->CreateTexture(dev, bbd.Width, bbd.Height, 1, D3DUSAGE_RENDERTARGET,
                                                      bbd.Format, D3DPOOL_DEFAULT, &rt1_tex, NULL)
                         : e2;
      e4 = SUCCEEDED(e3) ? rt1_tex->lpVtbl->GetSurfaceLevel(rt1_tex, 0, &rt1) : e3;
      mrt_ok = SUCCEEDED(e4) && rt1_tex != NULL && rt1 != NULL;
      e5 = dev->lpVtbl->CreatePixelShader(dev, g_st_ps_mrt, &ps_mrt);
      ps_ok = SUCCEEDED(e5) && ps_mrt != NULL;
      e6 = dev->lpVtbl->CreateVertexShader(dev, g_st_vs_vtex, &vs_vtex);
      vs_ok = SUCCEEDED(e6) && vs_vtex != NULL;
      e7 = dev->lpVtbl->CreateVertexDeclaration(dev, g_st_vtex_decl, &decl_vtex);
      decl_ok = SUCCEEDED(e7) && decl_vtex != NULL;
      e8 = dev->lpVtbl->CreateDepthStencilSurface(dev, 256, 256, D3DFMT_D24S8, D3DMULTISAMPLE_NONE, 0, TRUE,
                                                  &ds, NULL);
      ds_fmt = D3DFMT_D24S8;
      if (FAILED(e8)) {
         e8 = dev->lpVtbl->CreateDepthStencilSurface(dev, 256, 256, D3DFMT_D16, D3DMULTISAMPLE_NONE, 0, TRUE,
                                                     &ds, NULL);
         ds_fmt = D3DFMT_D16;
      }
      ds_ok = SUCCEEDED(e8) && ds != NULL;
      yellow_ok = st_make_solid_tex(dev, 4, 1, yellow, "states-yellow", &tex_yellow);
      srgb_ok = st_make_solid_tex(dev, 4, 1, srgb137, "states-srgb137", &tex_srgb);
      mip_ok = st_make_solid_tex(dev, 256, 3, mip_colors, "states-mip-rgb", &tex_mip);
      printf("  st: ext rt1 %lux%lu fmt=0x%08lx getrt/getdesc/rt1/getsurf = 0x%08lx 0x%08lx 0x%08lx 0x%08lx; "
             "ps=0x%08lx vs=0x%08lx decl=0x%08lx; depth %s create=0x%08lx\n",
             (unsigned long)bbd.Width, (unsigned long)bbd.Height, (unsigned long)bbd.Format, (unsigned long)e1,
             (unsigned long)e2, (unsigned long)e3, (unsigned long)e4, (unsigned long)e5, (unsigned long)e6,
             (unsigned long)e7, ds_fmt == D3DFMT_D24S8 ? "D24S8" : "D16(fallback)", (unsigned long)e8);
      ext_ok = mrt_ok && ps_ok && vs_ok && decl_ok && ds_ok && yellow_ok && srgb_ok && mip_ok;
   }
   /* 坐标环绕相与双源混合相的资源：4x1 四色纹理（列依次红、绿、蓝、黄）与三个着色器 */
   {
      static const unsigned char cols[4][3] = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 255, 0 } };
      HRESULT w1 = dev->lpVtbl->CreateVertexShader(dev, g_st_vs_wrap, &vs_wrap);
      HRESULT w2 = dev->lpVtbl->CreatePixelShader(dev, g_st_ps_wrap, &ps_wrap);
      HRESULT w3 = dev->lpVtbl->CreatePixelShader(dev, g_st_ps_dual, &ps_dual);
      int wtex_ok = st_make_texels(dev, 4, 1, cols, "st", "red-green-blue-yellow", &tex_wrap);
      printf("  st: ext wrap vs=0x%08lx ps=0x%08lx; dualsrc ps=0x%08lx\n", (unsigned long)w1, (unsigned long)w2,
             (unsigned long)w3);
      wrap_ok = wtex_ok && SUCCEEDED(w1) && vs_wrap != NULL && SUCCEEDED(w2) && ps_wrap != NULL;
      dual_ok = SUCCEEDED(w3) && ps_dual != NULL;
      ext_ok = ext_ok && wrap_ok && dual_ok;
   }
   test_result(ext_ok, "st_extobj");

   /* 各相公共状态：剔除关、单位世界/观察/投影矩阵（未变换顶点的三相走它；点相是 XYZRHW，矩阵不起作用） */
   memset(&ident, 0, sizeof(ident));
   ident._11 = ident._22 = ident._33 = ident._44 = 1.0f;
   g_step = "st_state";
   {
      HRESULT s1 = dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
      HRESULT s2 = SUCCEEDED(s1) ? dev->lpVtbl->SetTransform(dev, D3DTS_WORLD, &ident) : s1;
      HRESULT s3 = SUCCEEDED(s2) ? dev->lpVtbl->SetTransform(dev, D3DTS_VIEW, &ident) : s2;
      HRESULT s4 = SUCCEEDED(s3) ? dev->lpVtbl->SetTransform(dev, D3DTS_PROJECTION, &ident) : s3;
      printf("  st: Cull/World/View/Proj = 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n", (unsigned long)s1,
             (unsigned long)s2, (unsigned long)s3, (unsigned long)s4);
      state_ok = SUCCEEDED(s4);
   }
   test_result(state_ok, "st_state");
   if (!state_ok) {
      st_skip_phases(0);
      goto cleanup;
   }

   /* 点精灵相的顶点（只在这一相画）：屏幕 (128,128)，64x64 的点占像素 [96,160) 见方；
      颜色白（纹理颜色经 MODULATE 直通），顶点 UV (0,0) 只在坐标生成不生效时才会被采样 */
   pv[0] = 128.0f;
   pv[1] = 128.0f;
   pv[2] = 0.0f;
   pv[3] = 1.0f;
   memcpy(&pv[4], &pv_white, sizeof(DWORD));
   pv[5] = 0.0f;
   pv[6] = 0.0f;
   psize = ff_f2d(64.0f);
   plane[0] = 1.0f;
   plane[1] = 0.0f;
   plane[2] = 0.0f;
   plane[3] = 0.0f;

   for (i = 0; i < ST_PHASE_COUNT; i++) {
      const st_pt *pts = g_st_phases[i].pts;
      const int npts = g_st_phases[i].npts;
      float verts[3][4]; /* XYZ + DIFFUSE，步距 16 字节（原有四相用） */
      int v, dep_ok = 1;

      snprintf(draw_nm, sizeof(draw_nm), "st_draw%d", i + 1);
      snprintf(read_nm, sizeof(read_nm), "st_read%d", i + 1);
      if (i == 2)
         dep_ok = tex_ok; /* 点精灵相要 2x2 四色纹理 */
      else if (i == 7) {
         dep_ok = ds_ok && bias_caps; /* 深度偏移相要深度缓冲与 D3DPRASTERCAPS_DEPTHBIAS */
         if (!bias_caps)
            printf("  st: SKIP %s reason=no-D3DPRASTERCAPS_DEPTHBIAS raster_caps=0x%08lx\n", read_nm,
                   (unsigned long)caps.RasterCaps);
      }
      else if (i == 8)
         dep_ok = ds_ok && ds_fmt == D3DFMT_D24S8; /* 双面模板要带模板位的 D24S8 */
      else if (i == 11)
         dep_ok = mrt_ok && ps_ok; /* MRT 要第 2 个渲染目标与 ps_2_0 */
      else if (i == 12)
         dep_ok = tex_ok; /* 采样边框相用 2x2 四色纹理 */
      else if (i == 13)
         dep_ok = yellow_ok;
      else if (i == 14)
         dep_ok = mip_ok;
      else if (i == 15)
         dep_ok = srgb_ok;
      else if (i == 16)
         dep_ok = yellow_ok && vs_ok && decl_ok;
      else if (i == ST_PHASE_WRAP)
         dep_ok = wrap_ok;
      else if (i == ST_PHASE_USEW) {
         dep_ok = ds_ok && wbuf_caps; /* W 缓冲取值相要深度缓冲与 D3DPRASTERCAPS_WBUFFER */
         if (!wbuf_caps)
            printf("  st: SKIP %s reason=no-D3DPRASTERCAPS_WBUFFER raster_caps=0x%08lx (D3DZB_USEW is valid only "
                   "when the device reports W-buffering)\n",
                   read_nm, (unsigned long)caps.RasterCaps);
      }
      else if (i == ST_PHASE_BIASMAX) {
         dep_ok = ds_ok && bias_caps; /* 同深度偏移相 */
         if (!bias_caps)
            printf("  st: SKIP %s reason=no-D3DPRASTERCAPS_DEPTHBIAS raster_caps=0x%08lx\n", read_nm,
                   (unsigned long)caps.RasterCaps);
      }
      else if (i == ST_PHASE_DUALSRC) {
         dep_ok = dual_ok && dual_caps;
         if (!dual_caps)
            printf("  st: SKIP %s reason=no-D3DPBLENDCAPS_SRCCOLOR2 src_blend_caps=0x%08lx "
                   "dest_blend_caps=0x%08lx\n",
                   read_nm, (unsigned long)caps.SrcBlendCaps, (unsigned long)caps.DestBlendCaps);
      }
      if (!dep_ok) {
         /* 依赖的资源没建成，本相无从谈起：打 SKIP */
         test_skip(draw_nm);
         test_skip(read_nm);
         continue;
      }
      if (i < 4) {
         for (v = 0; v < 3; v++) {
            verts[v][0] = g_ff_pos[v][0];
            verts[v][1] = g_ff_pos[v][1];
            verts[v][2] = g_ff_pos[v][2];
            memcpy(&verts[v][3], &g_st_tri_colors[i][v], sizeof(DWORD));
         }
      }

      g_step = "st_draw";
      {
         HRESULT h1 = dev->lpVtbl->BeginScene(dev);
         HRESULT h2 = SUCCEEDED(h1) ? dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0)
                                    : h1;
         /* 五个状态每相显式设全：四个开关被测项置 1、其余置 0，光照一律关（互不叠加） */
         HRESULT h3 = SUCCEEDED(h2) ? dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHATESTENABLE, (DWORD)(i == 0)) : h2;
         HRESULT h4 = SUCCEEDED(h3) ? dev->lpVtbl->SetRenderState(dev, D3DRS_CLIPPLANEENABLE, (DWORD)(i == 1)) : h3;
         HRESULT h5 = SUCCEEDED(h4) ? dev->lpVtbl->SetRenderState(dev, D3DRS_POINTSPRITEENABLE, (DWORD)(i == 2)) : h4;
         HRESULT h6 = SUCCEEDED(h5) ? dev->lpVtbl->SetRenderState(dev, D3DRS_SRGBWRITEENABLE, (DWORD)(i == 3)) : h5;
         HRESULT h7 = SUCCEEDED(h6) ? dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, FALSE) : h6;
         HRESULT hf = h7;
         if (i == 0) {
            /* Alpha 测试相：GREATEREQUAL/128；阶段 0 直通顶点色与顶点 Alpha，不绑纹理 */
            HRESULT a1 = SUCCEEDED(h7) ? dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHAFUNC, D3DCMP_GREATEREQUAL) : h7;
            HRESULT a2 = SUCCEEDED(a1) ? dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHAREF, 128) : a1;
            HRESULT a3 = SUCCEEDED(a2) ? dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE) : a2;
            HRESULT a4 = SUCCEEDED(a3)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1)
                            : a3;
            HRESULT a5 = SUCCEEDED(a4)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE)
                            : a4;
            HRESULT a6 = SUCCEEDED(a5)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1)
                            : a5;
            HRESULT a7 = SUCCEEDED(a6)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE)
                            : a6;
            HRESULT a8 = SUCCEEDED(a7) ? dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)NULL) : a7;
            HRESULT a9 = SUCCEEDED(a8)
                            ? dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float))
                            : a8;
            HRESULT a10 = SUCCEEDED(a9) ? dev->lpVtbl->EndScene(dev) : a9;
            HRESULT a11 = SUCCEEDED(a10) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : a10;
            printf("  st[0] alpha: Begin/Clear/AtEn/CpEn/PsEn/SrEn/Lgt/Func/Ref/Fvf/CoOp/CoArg/ApOp/ApArg/"
                   "Tex/Draw/End/Present = 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx "
                   "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
                   (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4, (unsigned long)h5,
                   (unsigned long)h6, (unsigned long)h7, (unsigned long)a1, (unsigned long)a2, (unsigned long)a3,
                   (unsigned long)a4, (unsigned long)a5, (unsigned long)a6, (unsigned long)a7, (unsigned long)a8,
                   (unsigned long)a9, (unsigned long)a10, (unsigned long)a11);
            hf = a11;
         } else if (i == 1) {
            /* 裁剪面相：平面 (1,0,0,0)，D3D9 保留点积 >= 0 的一侧；单位变换下点积就是 NDC x */
            HRESULT b1 = SUCCEEDED(h7) ? dev->lpVtbl->SetClipPlane(dev, 0, plane) : h7;
            HRESULT b2 = SUCCEEDED(b1) ? dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE) : b1;
            HRESULT b3 = SUCCEEDED(b2)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1)
                            : b2;
            HRESULT b4 = SUCCEEDED(b3)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE)
                            : b3;
            HRESULT b5 = SUCCEEDED(b4)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1)
                            : b4;
            HRESULT b6 = SUCCEEDED(b5)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE)
                            : b5;
            HRESULT b7 = SUCCEEDED(b6) ? dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)NULL) : b6;
            HRESULT b8 = SUCCEEDED(b7)
                            ? dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float))
                            : b7;
            HRESULT b9 = SUCCEEDED(b8) ? dev->lpVtbl->EndScene(dev) : b8;
            HRESULT b10 = SUCCEEDED(b9) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : b9;
            printf("  st[1] clip: Begin/Clear/AtEn/CpEn/PsEn/SrEn/Lgt/Plane/Fvf/CoOp/CoArg/ApOp/ApArg/"
                   "Tex/Draw/End/Present = 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx "
                   "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
                   (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4, (unsigned long)h5,
                   (unsigned long)h6, (unsigned long)h7, (unsigned long)b1, (unsigned long)b2, (unsigned long)b3,
                   (unsigned long)b4, (unsigned long)b5, (unsigned long)b6, (unsigned long)b7, (unsigned long)b8,
                   (unsigned long)b9, (unsigned long)b10);
            hf = b10;
         } else if (i == 2) {
            /* 点精灵相：POINTSIZE=64（XYZRHW 顶点的屏幕像素），最近采样，阶段 0 纹理 x 顶点色 */
            HRESULT c1 = SUCCEEDED(h7) ? dev->lpVtbl->SetRenderState(dev, D3DRS_POINTSIZE, psize) : h7;
            HRESULT c2 = SUCCEEDED(c1) ? dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT) : c1;
            HRESULT c3 = SUCCEEDED(c2) ? dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT) : c2;
            HRESULT c4 = SUCCEEDED(c3) ? dev->lpVtbl->SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1) : c3;
            HRESULT c5 = SUCCEEDED(c4)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE)
                            : c4;
            HRESULT c6 = SUCCEEDED(c5)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE)
                            : c5;
            HRESULT c7 = SUCCEEDED(c6)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE)
                            : c6;
            HRESULT c8 = SUCCEEDED(c7)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1)
                            : c7;
            HRESULT c9 = SUCCEEDED(c8)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE)
                            : c8;
            HRESULT c10 = SUCCEEDED(c9) ? dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)tex) : c9;
            HRESULT c11 = SUCCEEDED(c10)
                             ? dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_POINTLIST, 1, pv, 7 * sizeof(float))
                             : c10;
            HRESULT c12 = SUCCEEDED(c11) ? dev->lpVtbl->EndScene(dev) : c11;
            HRESULT c13 = SUCCEEDED(c12) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : c12;
            printf("  st[2] point: Begin/Clear/AtEn/CpEn/PsEn/SrEn/Lgt/PSize/MinF/MagF/Fvf/CoOp/CoA1/CoA2/"
                   "ApOp/ApArg/Tex/Draw/End/Present = 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx "
                   "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx "
                   "0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
                   (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4, (unsigned long)h5,
                   (unsigned long)h6, (unsigned long)h7, (unsigned long)c1, (unsigned long)c2, (unsigned long)c3,
                   (unsigned long)c4, (unsigned long)c5, (unsigned long)c6, (unsigned long)c7, (unsigned long)c8,
                   (unsigned long)c9, (unsigned long)c10, (unsigned long)c11, (unsigned long)c12,
                   (unsigned long)c13);
            hf = c13;
         } else if (i == 3) {
            /* sRGB 相：阶段 0 直通顶点色（绿通道线性 64），写回时编码成 137 */
            HRESULT e1 = SUCCEEDED(h7) ? dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE) : h7;
            HRESULT e2 = SUCCEEDED(e1)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1)
                            : e1;
            HRESULT e3 = SUCCEEDED(e2)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE)
                            : e2;
            HRESULT e4 = SUCCEEDED(e3)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1)
                            : e3;
            HRESULT e5 = SUCCEEDED(e4)
                            ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE)
                            : e4;
            HRESULT e6 = SUCCEEDED(e5) ? dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)NULL) : e5;
            HRESULT e7 = SUCCEEDED(e6)
                            ? dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float))
                            : e6;
            HRESULT e8 = SUCCEEDED(e7) ? dev->lpVtbl->EndScene(dev) : e7;
            HRESULT e9 = SUCCEEDED(e8) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : e8;
            printf("  st[3] srgb: Begin/Clear/AtEn/CpEn/PsEn/SrEn/Lgt/Fvf/CoOp/CoArg/ApOp/ApArg/Tex/Draw/"
                   "End/Present = 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx "
                   "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
                   (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4, (unsigned long)h5,
                   (unsigned long)h6, (unsigned long)h7, (unsigned long)e1, (unsigned long)e2, (unsigned long)e3,
                   (unsigned long)e4, (unsigned long)e5, (unsigned long)e6, (unsigned long)e7, (unsigned long)e8,
                   (unsigned long)e9);
            hf = e9;
         } else if (i == 4) {
            /* 剔除相：CULL_CW 剔正面（屏幕上顺时针的三角形）。标准三角形
               （g_ff_pos，屏幕上逆时针）是背面，应保留；右移一份并交换后两个顶点得到顺时针
               三角形，应被剔掉。两组都画，一次读回两点即可判两个方向。 */
            const char *step = "reset";
            float cv[6][4];
            DWORD green = 0xFF00FF00ul, red = 0xFFFF0000ul, blue = 0xFF0000FFul;
            float tmp[4];
            hr = h7;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
            /* 右三角先用蓝铺在正下方：被剔掉时读回蓝，不依赖 Clear 的颜色转换
               （-states 的上一相开过 sRGB 写）。 */
            st_vert_xy(cv[3], 136.0f, 180.0f, 0.5f, blue);
            st_vert_xy(cv[4], 248.0f, 180.0f, 0.5f, blue);
            st_vert_xy(cv[5], 192.0f, 76.0f, 0.5f, blue);
            ST_TRY("drawu", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, &cv[3], 4 * sizeof(float)));
            ST_TRY("cull", dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_CW));
            for (v = 0; v < 3; v++) {
               cv[v][0] = g_ff_pos[v][0];
               cv[v][1] = g_ff_pos[v][1];
               cv[v][2] = g_ff_pos[v][2];
               memcpy(&cv[v][3], &green, sizeof(DWORD));
            }
            memcpy(&cv[3][3], &red, sizeof(DWORD));
            memcpy(&cv[4][3], &red, sizeof(DWORD));
            memcpy(&cv[5][3], &red, sizeof(DWORD));
            memcpy(tmp, cv[4], sizeof(tmp));
            memcpy(cv[4], cv[5], sizeof(tmp));
            memcpy(cv[5], tmp, sizeof(tmp));
            ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, cv, 4 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: cull=cw draw/end/present %s hr=0x%08lx\n", i, g_st_phases[i].name,
                   SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 5 || i == 6) {
            /* 填充模式相：5 是线框（WIREFRAME）、6 是点（POINT）。三角形盖住
               (128,145)，线框/点填充下三角形内部只有底色；线框相的底边在 y=180.0（g_st_fill_pos，
               线穿过 180 行像素中心），点填充相用标准三角形，顶点 (128,76) 处有点。
               6 相在 D3D9On12 里若被折成实心，读回会看见内部有绿，记为失败。 */
            const char *step = "reset";
            DWORD green = 0xFF00FF00ul;
            hr = h7;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("fill", dev->lpVtbl->SetRenderState(dev, D3DRS_FILLMODE,
                                                       i == 5 ? D3DFILL_WIREFRAME : D3DFILL_POINT));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
            for (v = 0; v < 3; v++) {
               const float *p = i == 5 ? g_st_fill_pos[v] : g_ff_pos[v];
               verts[v][0] = p[0];
               verts[v][1] = p[1];
               verts[v][2] = p[2];
               memcpy(&verts[v][3], &green, sizeof(DWORD));
            }
            ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: fill=%s draw/end/present %s hr=0x%08lx\n", i, g_st_phases[i].name,
                   i == 5 ? "wireframe" : "point", SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 7) {
            /* 深度偏移相：深度测试 LESS。先画无偏移的红三角形（z=0.5，写深度），
               再以 DEPTHBIAS=-0.25 画同位置的绿三角形；负偏移把它推到 z=0.25，深度测试
               通过并盖住红。偏移不生效时绿与红同深度，LESS 失败，读回红。
               D3DRS_DEPTHBIAS 的单位是归一化深度（直接加到 [0,1] 的深度值上），取值要在
               [-1,1] 内：D3D9On12 按深度格式乘 2^24（D24）或 2^16（D16）换成 D3D12 的整数
               DepthBias，-0.25 换算后是整数；-1000 这类越界值乘出来超出 INT32 的范围，
               换算结果没有定义（开发板上得到 INT_MIN）。 */
            const char *step = "reset";
            DWORD red = 0xFFFF0000ul, green = 0xFF00FF00ul;
            DWORD clearflags;
            hr = h7;
            clearflags = D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER |
                         (ds_fmt == D3DFMT_D24S8 ? D3DCLEAR_STENCIL : 0);
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("ds", dev->lpVtbl->SetDepthStencilSurface(dev, ds));
            ST_TRY("clearz", dev->lpVtbl->Clear(dev, 0, NULL, clearflags, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("zen", dev->lpVtbl->SetRenderState(dev, D3DRS_ZENABLE, TRUE));
            ST_TRY("zfunc", dev->lpVtbl->SetRenderState(dev, D3DRS_ZFUNC, D3DCMP_LESS));
            ST_TRY("zwrite", dev->lpVtbl->SetRenderState(dev, D3DRS_ZWRITEENABLE, TRUE));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
            for (v = 0; v < 3; v++) {
               verts[v][0] = g_ff_pos[v][0];
               verts[v][1] = g_ff_pos[v][1];
               verts[v][2] = g_ff_pos[v][2];
               memcpy(&verts[v][3], &red, sizeof(DWORD));
            }
            ST_TRY("draw1", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            for (v = 0; v < 3; v++)
               memcpy(&verts[v][3], &green, sizeof(DWORD));
            ST_TRY("bias", dev->lpVtbl->SetRenderState(dev, D3DRS_DEPTHBIAS, ff_f2d(-0.25f)));
            ST_TRY("draw2", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: depthbias=-0.25 draw1/bias/draw2/end/present %s hr=0x%08lx\n", i,
                   g_st_phases[i].name, SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 8) {
            /* 双面模板相：TWOSIDEDSTENCILMODE 打开后，CW 面走 D3DRS_STENCIL* 一组
               （PASS=INVERT，0 -> 0xFF），CCW 面走 D3DRS_CCW_STENCIL* 一组（PASS=KEEP）。
               两个相反绕序的三角形分别画在左、右半边；再用 EQUAL 0xFF 重画两个三角形，只有 CW 面
               （右半）的区域变绿。两面的状态若被混用（单面实现），左右两半都会绿。 */
            const char *step = "reset";
            float sv[6][4];
            DWORD white = 0xFFFFFFFFul, green = 0xFF00FF00ul;
            hr = h7;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("ds", dev->lpVtbl->SetDepthStencilSurface(dev, ds));
            ST_TRY("clear", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL,
                                               TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("sten", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILENABLE, TRUE));
            ST_TRY("func", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILFUNC, D3DCMP_ALWAYS));
            ST_TRY("ref", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILREF, 0));
            ST_TRY("mask", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILMASK, 0xFF));
            ST_TRY("wmask", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILWRITEMASK, 0xFF));
            ST_TRY("fail", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILFAIL, D3DSTENCILOP_KEEP));
            ST_TRY("zfail", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILZFAIL, D3DSTENCILOP_KEEP));
            ST_TRY("pass", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILPASS, D3DSTENCILOP_INVERT));
            ST_TRY("two", dev->lpVtbl->SetRenderState(dev, D3DRS_TWOSIDEDSTENCILMODE, TRUE));
            ST_TRY("ccwfunc", dev->lpVtbl->SetRenderState(dev, D3DRS_CCW_STENCILFUNC, D3DCMP_ALWAYS));
            ST_TRY("ccwfail", dev->lpVtbl->SetRenderState(dev, D3DRS_CCW_STENCILFAIL, D3DSTENCILOP_KEEP));
            ST_TRY("ccwzfail", dev->lpVtbl->SetRenderState(dev, D3DRS_CCW_STENCILZFAIL, D3DSTENCILOP_KEEP));
            ST_TRY("ccwpass", dev->lpVtbl->SetRenderState(dev, D3DRS_CCW_STENCILPASS, D3DSTENCILOP_KEEP));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
            /* 第一遍只写模板，不写颜色：两个三角形的位置保持底色 */
            ST_TRY("cwm0", dev->lpVtbl->SetRenderState(dev, D3DRS_COLORWRITEENABLE, 0));
            /* 左：屏幕逆时针（背面）；右：屏幕顺时针（正面） */
            st_vert_xy(sv[0], 16.0f, 240.0f, 0.5f, white);
            st_vert_xy(sv[1], 112.0f, 240.0f, 0.5f, white);
            st_vert_xy(sv[2], 16.0f, 80.0f, 0.5f, white);
            st_vert_xy(sv[3], 240.0f, 240.0f, 0.5f, white);
            st_vert_xy(sv[4], 144.0f, 240.0f, 0.5f, white);
            st_vert_xy(sv[5], 240.0f, 80.0f, 0.5f, white);
            ST_TRY("draw1", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, sv, 4 * sizeof(float)));
            ST_TRY("cwm", dev->lpVtbl->SetRenderState(dev, D3DRS_COLORWRITEENABLE, 0x0F));
            /* 第二遍：模板等于 0xFF 的像素画绿，模板不再写 */
            ST_TRY("func2", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILFUNC, D3DCMP_EQUAL));
            ST_TRY("ref2", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILREF, 0xFF));
            ST_TRY("pass2", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILPASS, D3DSTENCILOP_KEEP));
            ST_TRY("wmask2", dev->lpVtbl->SetRenderState(dev, D3DRS_STENCILWRITEMASK, 0));
            ST_TRY("ccwfunc2", dev->lpVtbl->SetRenderState(dev, D3DRS_CCW_STENCILFUNC, D3DCMP_EQUAL));
            ST_TRY("ccwpass2", dev->lpVtbl->SetRenderState(dev, D3DRS_CCW_STENCILPASS, D3DSTENCILOP_KEEP));
            for (v = 0; v < 6; v++)
               memcpy(&sv[v][3], &green, sizeof(DWORD));
            ST_TRY("draw2", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 2, sv, 4 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: twosided draw1/state2/draw2/end/present %s hr=0x%08lx\n", i,
                   g_st_phases[i].name, SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 9) {
            /* 混合运算与独立 alpha 相：先铺底色 (60,80,0)，再以 BLENDOP=SUBTRACT、
               SRCBLEND=DESTBLEND=ONE 画 (200,150,0)：结果 = 200-60, 150-80, 0 = (140,70,0)。
               运算被忽略（默认 ADD）时是 (255,230,0)。SEPARATEALPHABLENDENABLE 与 alpha 因子
               设成 ONE/ZERO（若被错用到 RGB，结果会变成源色 (200,150,0)）。 */
            const char *step = "reset";
            DWORD dstc = 0xFF3C5000ul, srcc = 0xFFC89600ul;
            hr = h7;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
            for (v = 0; v < 3; v++) {
               verts[v][0] = g_ff_pos[v][0];
               verts[v][1] = g_ff_pos[v][1];
               verts[v][2] = g_ff_pos[v][2];
               memcpy(&verts[v][3], &dstc, sizeof(DWORD));
            }
            ST_TRY("draw1", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            ST_TRY("blend", dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHABLENDENABLE, TRUE));
            ST_TRY("bop", dev->lpVtbl->SetRenderState(dev, D3DRS_BLENDOP, D3DBLENDOP_SUBTRACT));
            ST_TRY("src", dev->lpVtbl->SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_ONE));
            ST_TRY("dst", dev->lpVtbl->SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_ONE));
            ST_TRY("sepa", dev->lpVtbl->SetRenderState(dev, D3DRS_SEPARATEALPHABLENDENABLE, TRUE));
            ST_TRY("bopa", dev->lpVtbl->SetRenderState(dev, D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD));
            ST_TRY("srca", dev->lpVtbl->SetRenderState(dev, D3DRS_SRCBLENDALPHA, D3DBLEND_ONE));
            ST_TRY("dsta", dev->lpVtbl->SetRenderState(dev, D3DRS_DESTBLENDALPHA, D3DBLEND_ZERO));
            for (v = 0; v < 3; v++)
               memcpy(&verts[v][3], &srcc, sizeof(DWORD));
            ST_TRY("draw2", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: subtract/one/one draw1/state/draw2/end/present %s hr=0x%08lx\n", i,
                   g_st_phases[i].name, SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 10) {
            /* 颜色写掩码相：COLORWRITEENABLE 只开红通道，画 (128,255,255) 的三角形：
               红通道写 128，绿蓝保留 Clear 的 64，读回 (128,64,64)。掩码不生效时读回
               (128,255,255)。顶点色不用白色，免得整块亮红。 */
            const char *step = "reset";
            DWORD cyan = 0xFF80FFFFul;
            hr = h7;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
            ST_TRY("mask", dev->lpVtbl->SetRenderState(dev, D3DRS_COLORWRITEENABLE, D3DCOLORWRITEENABLE_RED));
            for (v = 0; v < 3; v++) {
               verts[v][0] = g_ff_pos[v][0];
               verts[v][1] = g_ff_pos[v][1];
               verts[v][2] = g_ff_pos[v][2];
               memcpy(&verts[v][3], &cyan, sizeof(DWORD));
            }
            ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: write=red draw/end/present %s hr=0x%08lx\n", i, g_st_phases[i].name,
                   SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 11) {
            /* 多渲染目标相：ps_2_0 同时写 oC0 绿、oC1 蓝，RT1 是同格式的
               RENDERTARGET 纹理。后备缓冲读绿、RT1 读蓝；RT1 绑定失败或 oC1 没接上时
               RT1 读回底色。 */
            const char *step = "reset";
            DWORD white = 0xFFFFFFFFul;
            hr = h7;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("rt1", dev->lpVtbl->SetRenderTarget(dev, 1, rt1));
            ST_TRY("ps", dev->lpVtbl->SetPixelShader(dev, ps_mrt));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
            for (v = 0; v < 3; v++) {
               verts[v][0] = g_ff_pos[v][0];
               verts[v][1] = g_ff_pos[v][1];
               verts[v][2] = g_ff_pos[v][2];
               memcpy(&verts[v][3], &white, sizeof(DWORD));
            }
            ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: rt1+ps draw/end/present %s hr=0x%08lx\n", i, g_st_phases[i].name,
                   SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 12) {
            /* 采样寻址与边框色相：U/V 都是 BORDER，边框色黄，三个顶点 UV 全取
               (1.5,1.5)（在 [0,1] 外）。最近过滤下读回边框色黄；寻址退回 WRAP/CLAMP 时读到
               2x2 四色纹理的纹素（右上是绿、右下是品红），与黄分得开。 */
            const char *step = "reset";
            DWORD white = 0xFFFFFFFFul;
            hr = h7;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("addru", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_BORDER));
            ST_TRY("addrv", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_BORDER));
            ST_TRY("border", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_BORDERCOLOR, 0xFFFFFF00ul));
            ST_TRY("minf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT));
            ST_TRY("magf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT));
            ST_TRY("mipf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE));
            ST_TRY("arg1", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE));
            ST_TRY("arg2", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE));
            ST_TRY("tex", dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)tex));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1));
            for (v = 0; v < 3; v++) {
               verts[v][0] = g_ff_pos[v][0];
               verts[v][1] = g_ff_pos[v][1];
               verts[v][2] = g_ff_pos[v][2];
               memcpy(&verts[v][3], &white, sizeof(DWORD));
            }
            /* 顶点行要 6 个 float：复用局部数组，UV 全 1.5 */
            {
               float tv[3][6];
               for (v = 0; v < 3; v++) {
                  tv[v][0] = verts[v][0];
                  tv[v][1] = verts[v][1];
                  tv[v][2] = verts[v][2];
                  memcpy(&tv[v][3], &verts[v][3], sizeof(DWORD));
                  tv[v][4] = 1.5f;
                  tv[v][5] = 1.5f;
               }
               ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, tv, 6 * sizeof(float)));
            }
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: border draw/end/present %s hr=0x%08lx\n", i, g_st_phases[i].name,
                   SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 13) {
            /* 各向异性相：4x4 单色黄纹理盖满视口、UV 跨 128，缩小时走各向异性
               最小过滤（MAXANISOTROPY 取能力值，上限 16）。纹理单色，正确采样必是黄；
               状态不被接受时这一步的返回码会变；读回只证明采样通路，不能区分各向异性与其它过滤。能力值 1 时上限就是 1。 */
            const char *step = "reset";
            float tv[3][6];
            DWORD white = 0xFFFFFFFFul;
            DWORD maxa = caps.MaxAnisotropy > 16 ? 16 : caps.MaxAnisotropy;
            hr = h7;
            if (maxa < 1)
               maxa = 1;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("minf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_ANISOTROPIC));
            ST_TRY("magf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_LINEAR));
            ST_TRY("mipf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE));
            ST_TRY("maxa", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAXANISOTROPY, maxa));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE));
            ST_TRY("arg1", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE));
            ST_TRY("arg2", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE));
            ST_TRY("tex", dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)tex_yellow));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1));
            for (v = 0; v < 3; v++) {
               tv[v][0] = g_ff_pos[v][0];
               tv[v][1] = g_ff_pos[v][1];
               tv[v][2] = g_ff_pos[v][2];
               memcpy(&tv[v][3], &white, sizeof(DWORD));
               tv[v][4] = g_ff_uv[v][0] * 128.0f; /* 缩到约 2 纹素/像素，走缩小过滤 */
               tv[v][5] = g_ff_uv[v][1] * 128.0f;
            }
            ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, tv, 6 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: anisotropic max=%lu draw/end/present %s hr=0x%08lx\n", i,
                   g_st_phases[i].name, (unsigned long)maxa, SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 14) {
            /* mip 偏移相：256x256 三级纹理，0 级红、1 级绿、2 级蓝；标准三角形上
               UV 跨 1，纹素约 2.3 个/像素，自然 LOD 约 1.2（最近 mip 取 1 级绿）。MIPMAPLODBIAS=+3
               把 LOD 推到 4 以上，夹到 2 级，读回蓝；偏移不生效时读回 1 级绿。 */
            const char *step = "reset";
            DWORD white = 0xFFFFFFFFul;
            float tv[3][6];
            hr = h7;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("minf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT));
            ST_TRY("magf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT));
            ST_TRY("mipf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_POINT));
            ST_TRY("bias", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MIPMAPLODBIAS, ff_f2d(3.0f)));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE));
            ST_TRY("arg1", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE));
            ST_TRY("arg2", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE));
            ST_TRY("tex", dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)tex_mip));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1));
            for (v = 0; v < 3; v++) {
               tv[v][0] = g_ff_pos[v][0];
               tv[v][1] = g_ff_pos[v][1];
               tv[v][2] = g_ff_pos[v][2];
               memcpy(&tv[v][3], &white, sizeof(DWORD));
               tv[v][4] = g_ff_uv[v][0];
               tv[v][5] = g_ff_uv[v][1];
            }
            ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, tv, 6 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: bias=3 draw/end/present %s hr=0x%08lx\n", i, g_st_phases[i].name,
                   SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 15) {
            /* sRGB 采样相：4x4 纹理 RGB=(0,137,0)，SRGBTEXTURE 打开时 137/255 的
               sRGB 值解码成线性约 0.25（8 位 64），写进非 sRGB 后备缓冲读回绿 64；解码不生效
               时读回 137。 */
            const char *step = "reset";
            DWORD white = 0xFFFFFFFFul;
            float tv[3][6];
            hr = h7;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("srgb", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_SRGBTEXTURE, TRUE));
            ST_TRY("minf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT));
            ST_TRY("magf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT));
            ST_TRY("mipf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE));
            ST_TRY("arg1", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE));
            ST_TRY("arg2", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE));
            ST_TRY("tex", dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)tex_srgb));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1));
            for (v = 0; v < 3; v++) {
               tv[v][0] = g_ff_pos[v][0];
               tv[v][1] = g_ff_pos[v][1];
               tv[v][2] = g_ff_pos[v][2];
               memcpy(&tv[v][3], &white, sizeof(DWORD));
               tv[v][4] = 0.5f;
               tv[v][5] = 0.5f;
            }
            ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, tv, 6 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: srgb texture draw/end/present %s hr=0x%08lx\n", i, g_st_phases[i].name,
                   SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == 16) {
            /* 顶点纹理相：vs_3_0 从顶点采样器（D3DVERTEXTEXTURESAMPLER0）用
               texldl 取 (0.5,0.5) 的黄色纹素，输出到 oD0，固定功能像素阶段直通漫反射。
               顶点采样不生效时 oD0 为黑或着色器建不出来，读回不是黄。 */
            const char *step = "reset";
            float vv[3][3];
            hr = h7;
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("decl", dev->lpVtbl->SetVertexDeclaration(dev, decl_vtex));
            ST_TRY("vs", dev->lpVtbl->SetVertexShader(dev, vs_vtex));
            ST_TRY("vtex", dev->lpVtbl->SetTexture(dev, D3DVERTEXTEXTURESAMPLER0,
                                                   (IDirect3DBaseTexture9 *)tex_yellow));
            ST_TRY("vmin", dev->lpVtbl->SetSamplerState(dev, D3DVERTEXTEXTURESAMPLER0, D3DSAMP_MINFILTER,
                                                        D3DTEXF_POINT));
            ST_TRY("vmag", dev->lpVtbl->SetSamplerState(dev, D3DVERTEXTEXTURESAMPLER0, D3DSAMP_MAGFILTER,
                                                        D3DTEXF_POINT));
            ST_TRY("vmip", dev->lpVtbl->SetSamplerState(dev, D3DVERTEXTEXTURESAMPLER0, D3DSAMP_MIPFILTER,
                                                        D3DTEXF_NONE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
            for (v = 0; v < 3; v++) {
               vv[v][0] = g_ff_pos[v][0];
               vv[v][1] = g_ff_pos[v][1];
               vv[v][2] = g_ff_pos[v][2];
            }
            ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, vv, 3 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: vertex sampler draw/end/present %s hr=0x%08lx\n", i, g_st_phases[i].name,
                   SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == ST_PHASE_WRAP) {
            /* 坐标环绕相：WRAP0 取 D3DWRAPCOORD_0，第 0 组纹理坐标的 u 分量在三角形内走最短路径
               （几何与期望见 g_st_wrap_pts 上面的说明）。同一组顶点画两次：上面用已变换顶点
               （XYZRHW）加固定功能，下面用 vs_2_0/ps_2_0，两条顶点路径各判一次。
               WRAP0 在本相结束时恢复为 0，后面的相不受影响。 */
            const char *step = "reset";
            static const float wu[3] = { 0.8f, 0.2f, 0.8f }; /* 顶点次序：左上、右中、左下 */
            float tv[3][6];                                  /* 已变换：x,y,z,rhw,u,v */
            float sv[3][5];                                  /* 未变换：x,y,z,u,v */
            hr = h7;
            for (v = 0; v < 3; v++) {
               const float px = v == 1 ? ST_WRAP_XR : ST_WRAP_XL;
               const float py = ST_WRAP_Y0 + 0.5f * ST_WRAP_H * (float)v;
               tv[v][0] = px;
               tv[v][1] = py;
               tv[v][2] = 0.5f;
               tv[v][3] = 1.0f;
               tv[v][4] = wu[v];
               tv[v][5] = 0.5f;
               /* 未变换顶点按 st_vert_xy 的约定换到 NDC，落在同一列像素上，行下移 ST_WRAP_DY */
               sv[v][0] = (px + 0.5f - 128.0f) / 128.0f;
               sv[v][1] = 1.0f - (py + ST_WRAP_DY + 0.5f) / 128.0f;
               sv[v][2] = 0.5f;
               sv[v][3] = wu[v];
               sv[v][4] = 0.5f;
            }
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("wrap0", dev->lpVtbl->SetRenderState(dev, D3DRS_WRAP0, D3DWRAPCOORD_0));
            ST_TRY("addru", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg1", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE));
            ST_TRY("tex", dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)tex_wrap));
            ST_TRY("fvf1", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_TEX1));
            ST_TRY("draw1", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, tv, 6 * sizeof(float)));
            ST_TRY("fvf2", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_TEX1));
            ST_TRY("vs", dev->lpVtbl->SetVertexShader(dev, vs_wrap));
            ST_TRY("ps", dev->lpVtbl->SetPixelShader(dev, ps_wrap));
            ST_TRY("draw2", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, sv, 5 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            dev->lpVtbl->SetRenderState(dev, D3DRS_WRAP0, 0);
            printf("  st[%d] %s: wrap0=u rhw-draw/shader-draw/end/present %s hr=0x%08lx\n", i,
                   g_st_phases[i].name, hr == S_OK ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == ST_PHASE_USEW) {
            /* W 缓冲取值相：ZENABLE=D3DZB_USEW、ZFUNC=LESS、写深度。已变换顶点先画近的红三角
               （z=0.25，rhw=1，即 w=1），再在同一位置画远的绿三角（z=0.75，rhw=0.25，即 w=4）：
               Z 与 W 的远近次序相同，设备用 W 缓冲还是退回 Z 缓冲都应留下红。USEW 被当成
               关深度测试时后画的绿盖住红。 */
            const char *step = "reset";
            static const float zx[3] = { 72.0f, 184.0f, 128.0f }, zy[3] = { 180.0f, 180.0f, 76.0f };
            float zv[3][5]; /* x,y,z,rhw,diffuse */
            DWORD red = 0xFFFF0000ul, green = 0xFF00FF00ul;
            DWORD clearflags = D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | (ds_fmt == D3DFMT_D24S8 ? D3DCLEAR_STENCIL : 0);
            hr = h7;
            for (v = 0; v < 3; v++) {
               zv[v][0] = zx[v];
               zv[v][1] = zy[v];
               zv[v][2] = 0.25f;
               zv[v][3] = 1.0f;
               memcpy(&zv[v][4], &red, sizeof(DWORD));
            }
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("ds", dev->lpVtbl->SetDepthStencilSurface(dev, ds));
            ST_TRY("clearz", dev->lpVtbl->Clear(dev, 0, NULL, clearflags, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("usew", dev->lpVtbl->SetRenderState(dev, D3DRS_ZENABLE, D3DZB_USEW));
            ST_TRY("zfunc", dev->lpVtbl->SetRenderState(dev, D3DRS_ZFUNC, D3DCMP_LESS));
            ST_TRY("zwrite", dev->lpVtbl->SetRenderState(dev, D3DRS_ZWRITEENABLE, TRUE));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
            ST_TRY("draw1", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, zv, 5 * sizeof(float)));
            for (v = 0; v < 3; v++) {
               zv[v][2] = 0.75f;
               zv[v][3] = 0.25f;
               memcpy(&zv[v][4], &green, sizeof(DWORD));
            }
            ST_TRY("draw2", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, zv, 5 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: zenable=usew near-red/far-green/end/present %s hr=0x%08lx\n", i,
                   g_st_phases[i].name, hr == S_OK ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == ST_PHASE_BIASMAX) {
            /* 超大深度偏移相：同深度偏移相（深度测试 LESS，先画 z=0.5 的红三角写深度，再在同一位置
               画带负偏移的绿三角），偏移取 DEPTHBIAS=-1000。D3D9On12 乘 2^24（D24）或 2^16（D16）后
               转 INT32，饱和成 INT_MIN；D3D12 的 DepthBias 是 INT，INT_MIN 合法。规范的结果：
               偏移 -128（D24）或 -32768（D16），偏移后的深度钳制到视口的 MinDepth=0，绿盖过红。
               红之前先在右侧画一个蓝三角作对照（不带偏移，与红绿不重叠）。 */
            const char *step = "reset";
            DWORD red = 0xFFFF0000ul, green = 0xFF00FF00ul, blue = 0xFF0000FFul;
            float bv[3][4];
            DWORD clearflags;
            hr = h7;
            clearflags = D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER |
                         (ds_fmt == D3DFMT_D24S8 ? D3DCLEAR_STENCIL : 0);
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("ds", dev->lpVtbl->SetDepthStencilSurface(dev, ds));
            ST_TRY("clearz", dev->lpVtbl->Clear(dev, 0, NULL, clearflags, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("zen", dev->lpVtbl->SetRenderState(dev, D3DRS_ZENABLE, TRUE));
            ST_TRY("zfunc", dev->lpVtbl->SetRenderState(dev, D3DRS_ZFUNC, D3DCMP_LESS));
            ST_TRY("zwrite", dev->lpVtbl->SetRenderState(dev, D3DRS_ZWRITEENABLE, TRUE));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
            st_vert_xy(bv[0], 136.0f, 180.0f, 0.5f, blue);
            st_vert_xy(bv[1], 248.0f, 180.0f, 0.5f, blue);
            st_vert_xy(bv[2], 192.0f, 76.0f, 0.5f, blue);
            ST_TRY("drawb", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, bv, 4 * sizeof(float)));
            for (v = 0; v < 3; v++) {
               verts[v][0] = g_ff_pos[v][0];
               verts[v][1] = g_ff_pos[v][1];
               verts[v][2] = g_ff_pos[v][2];
               memcpy(&verts[v][3], &red, sizeof(DWORD));
            }
            ST_TRY("draw1", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            for (v = 0; v < 3; v++)
               memcpy(&verts[v][3], &green, sizeof(DWORD));
            ST_TRY("bias", dev->lpVtbl->SetRenderState(dev, D3DRS_DEPTHBIAS, ff_f2d(-1000.0f)));
            ST_TRY("draw2", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            ST_TRY("unbias", dev->lpVtbl->SetRenderState(dev, D3DRS_DEPTHBIAS, 0));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: depthbias=-1000 blue/draw1/bias/draw2/end/present %s hr=0x%08lx\n", i,
                   g_st_phases[i].name, hr == S_OK ? "ok" : step, (unsigned long)hr);
            hf = hr;
         } else if (i == ST_PHASE_DUALSRC) {
            /* 双源混合相：先用固定功能铺中灰 (128,128,128) 的三角形，再换上写 oC0、oC1 的 ps_2_0，
               以 SRCBLEND=ONE、DESTBLEND=SRCCOLOR2、BLENDOP=ADD 在同一位置画一次：
               结果 = oC0 + 底色 × oC1（取值见 g_st_dual_pts 上面的说明）。第 1 个渲染目标不绑，
               oC1 只作混合因子。 */
            const char *step = "reset";
            DWORD gray = 0xFF808080ul;
            hr = h7;
            for (v = 0; v < 3; v++) {
               verts[v][0] = g_ff_pos[v][0];
               verts[v][1] = g_ff_pos[v][1];
               verts[v][2] = g_ff_pos[v][2];
               memcpy(&verts[v][3], &gray, sizeof(DWORD));
            }
            ST_TRY("reset", st_reset_states(dev));
            ST_TRY("clear2", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
            ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
            ST_TRY("op", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
            ST_TRY("arg", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
            ST_TRY("draw1", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            ST_TRY("ps", dev->lpVtbl->SetPixelShader(dev, ps_dual));
            ST_TRY("blend", dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHABLENDENABLE, TRUE));
            ST_TRY("bop", dev->lpVtbl->SetRenderState(dev, D3DRS_BLENDOP, D3DBLENDOP_ADD));
            ST_TRY("src", dev->lpVtbl->SetRenderState(dev, D3DRS_SRCBLEND, D3DBLEND_ONE));
            ST_TRY("dst", dev->lpVtbl->SetRenderState(dev, D3DRS_DESTBLEND, D3DBLEND_SRCCOLOR2));
            ST_TRY("draw2", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 4 * sizeof(float)));
            ST_TRY("end", dev->lpVtbl->EndScene(dev));
            ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
            printf("  st[%d] %s: one/srccolor2 gray-draw/dual-draw/end/present %s hr=0x%08lx\n", i,
                   g_st_phases[i].name, hr == S_OK ? "ok" : step, (unsigned long)hr);
            hf = hr;
         }
         /* 坐标环绕及其后各相要求整条调用链（含 Present）的返回码恰为 0：SetRenderState 不把驱动入口的失败交回
            应用，运行时记下后在下一次 Present 报出。
            例外：-9on12 下双源混合相回 E_INVALIDARG 时记 SKIP。D3D9On12 把 0 号渲染目标的混合设置
            抄给 1～7 号且开 IndependentBlendEnable，D3D12 运行时的混合状态核对（D3D12Core 的
            CCreateBlendStateValidator::Validate："Dual-source color blending cannot be used when
            BlendEnable is set for a RenderTarget above 0"）在进驱动之前拒绝这份管线状态，D3D9On12
            把 E_INVALIDARG 留到 Present 报出。 */
         if (i == ST_PHASE_DUALSRC && g_9on12 && hf == E_INVALIDARG) {
            printf("  st: SKIP %s reason=d3d9on12-dual-source-rejected-by-d3d12-runtime hr=0x%08lx "
                   "(D3D9On12 copies the RenderTarget[0] blend with SRC1 factors to RenderTargets 1-7 "
                   "and the D3D12 runtime rejects the pipeline state before it reaches the driver)\n",
                   draw_nm, (unsigned long)hf);
            dual_rejected = 1;
            test_skip_reason(draw_nm, "d3d9on12-dual-source-rejected-by-d3d12-runtime");
         } else {
            test_hr(i >= ST_PHASE_WRAP ? hf == S_OK : SUCCEEDED(hf), draw_nm, hf);
         }
      }

      /* 防闪烁：每幅画面保持约 1.1 秒（至少 1 秒），期间没有别的变化；Linkr 截图在这 1.1 秒里做 */
      g_step = "st_hold";
      pump_for_ms(TRI_HOLD_MS);

      if (dual_rejected) {
         /* 只管被拒的这一相：清掉标志，后面的相照常读回 */
         dual_rejected = 0;
         /* 管线状态没建成，第二次绘制没有执行，读回只剩灰底，不判 */
         test_skip_reason(read_nm, "d3d9on12-dual-source-rejected-by-d3d12-runtime");
         continue;
      }

      g_step = "st_read";
      {
         unsigned long got[4] = { 0, 0, 0, 0 };
         HRESULT last = E_FAIL;
         int got_all = st_read_points(dev, pts, npts, got, &last);
         int match = got_all;
         int k;
         for (k = 0; k < npts && match; k++)
            if (got[k] != pts[k].want)
               match = 0;
         printf("  st_read[%d] %s:", i, g_st_phases[i].name);
         for (k = 0; k < npts; k++)
            printf(" (%d,%d) got=0x%08lx want=0x%08lx", pts[k].x, pts[k].y, got[k], pts[k].want);
         printf(" match=%s\n", match ? "yes" : "no");
         if (!match && !got_all)
            printf("  st_read[%d]: API failure hr=0x%08lx\n", i, (unsigned long)last);
         if (i == 5) {
            /* 线框相的诊断列（记录，不判）：底边应只亮 180 行 */
            st_pt col[ST_FILL_DIAG_N];
            unsigned long cg[ST_FILL_DIAG_N];
            HRESULT ch = E_FAIL;
            for (k = 0; k < ST_FILL_DIAG_N; k++) {
               col[k].x = 128;
               col[k].y = ST_FILL_DIAG_Y0 + k;
               col[k].want = 0;
            }
            if (st_read_points(dev, col, ST_FILL_DIAG_N, cg, &ch)) {
               printf("  st_diag[%d] %s: column x=128 y=%d..%d:", i, g_st_phases[i].name, ST_FILL_DIAG_Y0,
                      ST_FILL_DIAG_Y0 + ST_FILL_DIAG_N - 1);
               for (k = 0; k < ST_FILL_DIAG_N; k++)
                  printf(" %d=0x%06lx", col[k].y, cg[k]);
               printf("\n");
            } else {
               printf("  st_diag[%d] %s: column readback failed hr=0x%08lx\n", i, g_st_phases[i].name,
                      (unsigned long)ch);
            }
         }
         if (i == 11) {
            /* 多渲染目标相：再读第 1 个渲染目标，中心应是 oC1 的蓝。读完解绑，后面的相
               的 Clear 只碰后备缓冲。 */
            IDirect3DSurface9 *rt1s = NULL;
            unsigned long g1 = 0;
            HRESULT gh = dev->lpVtbl->GetRenderTarget(dev, 1, &rt1s);
            HRESULT lh = E_FAIL;
            int ok1 = SUCCEEDED(gh) && rt1s != NULL &&
                      st_read_surface_points(dev, rt1s, g_st_mrt1_pt, 1, &g1, &lh);
            int m1 = ok1 && g1 == g_st_mrt1_pt[0].want;
            printf("  st_read[%d] rt1: (%d,%d) got=0x%08lx want=0x%08lx match=%s\n", i, g_st_mrt1_pt[0].x,
                   g_st_mrt1_pt[0].y, g1, g_st_mrt1_pt[0].want, m1 ? "yes" : "no");
            if (!m1)
               printf("  st_read[%d] rt1: getrt hr=0x%08lx read hr=0x%08lx\n", i, (unsigned long)gh,
                      (unsigned long)lh);
            match = match && m1;
            if (rt1s)
               rt1s->lpVtbl->Release(rt1s);
            dev->lpVtbl->SetRenderTarget(dev, 1, NULL);
         }
         test_result(match, read_nm);
      }
   }

cleanup:
   /* 先隐藏再释放设备，窗口不会在销毁瞬间闪回别的颜色（-clear 同款顺序） */
   if (w)
      ShowWindow(w, SW_HIDE);
   if (ps_dual)
      ps_dual->lpVtbl->Release(ps_dual);
   if (ps_wrap)
      ps_wrap->lpVtbl->Release(ps_wrap);
   if (vs_wrap)
      vs_wrap->lpVtbl->Release(vs_wrap);
   if (tex_wrap)
      tex_wrap->lpVtbl->Release(tex_wrap);
   if (decl_vtex)
      decl_vtex->lpVtbl->Release(decl_vtex);
   if (vs_vtex)
      vs_vtex->lpVtbl->Release(vs_vtex);
   if (ps_mrt)
      ps_mrt->lpVtbl->Release(ps_mrt);
   if (ds)
      ds->lpVtbl->Release(ds);
   if (rt1)
      rt1->lpVtbl->Release(rt1);
   if (rt1_tex)
      rt1_tex->lpVtbl->Release(rt1_tex);
   if (tex_mip)
      tex_mip->lpVtbl->Release(tex_mip);
   if (tex_srgb)
      tex_srgb->lpVtbl->Release(tex_srgb);
   if (tex_yellow)
      tex_yellow->lpVtbl->Release(tex_yellow);
   if (tex)
      tex->lpVtbl->Release(tex);
   if (dev)
      dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -ff2：多灯光、镜面、顶点雾与表雾、纹理坐标变换 ----------------------------------------------
 * 八相各一幅静止画面，每幅 Present 后保持约 1.1 秒并读回比对。前五相用固定功能光照（D3DRS_LIGHTING），
 * 中间两相用固定功能雾，最后一相用固定功能的纹理坐标变换。固定功能由 d3d9.dll 的转换器转成着色器再交给
 * 驱动，探针只调公开 API；转换不生效时读回值与期望值对不上，相就失败。
 *
 * 灯光相的取值与判定依据（顶点全在 z=0.5 平面，世界/观察/投影都是单位阵）：
 *   dir    方向光 Direction=(0,0,1)（向 +z 行进），三角形顶点法线 (0,0,-1)，N·L=1；顶点色白、
 *          漫反射材质源是顶点色（D3DMCS_COLOR1，D3D9 缺省），灯漫反射绿 → 读回纯绿。
 *   point  点光源在 (0,0,0)，点精灵的唯一顶点在 (0,0,0.5)：从顶点看灯 L=(0,0,-1)，N·L=1；
 *          Attenuation0=1、其余两项 0、Range=10（远大于顶点距离 0.5）→ 衰减恒 1；点尺寸 64 像素，
 *          读回点中心是纯绿。
 *   spot   聚光灯在 (0,0,0)、方向 (0,0,1)，顶点在轴上（夹角 0），Theta=Phi=90°（半角 45°）→
 *          聚光因子恒 1；衰减与前一项相同；读回纯绿。
 *   multi  三盏灯同时开（方向红、点绿、聚光蓝），三者的 N·L 与衰减都是 1，漫反射相加为白，
 *          读回 0x00FFFFFF。多灯相加不生效时读回单色或暗色。
 *   spec   方向灯漫反射 0、镜面绿；材质镜面白、Power=8、镜面材质源是材质；顶点在 (0,0,0.5)、
 *          眼睛在原点，V=(0,0,-1)，H=normalize(L+V)=(0,0,-1)，N·H=1 → 镜面项恒 1，读回纯绿。
 *          镜面不生效时读回黑色（材质漫反射设 0，排除漫反射混进来）。
 *   vfog   只开顶点雾（FOGVERTEXMODE=LINEAR、FOGTABLEMODE=NONE），start=0.4、end=0.49，
 *          顶点 z=0.5 ≥ end，雾因子夹到 0，读回纯雾色蓝。
 *   tfog   只开表雾（FOGVERTEXMODE=NONE、FOGTABLEMODE=LINEAR），参数与前一项相同，读回纯雾色蓝。
 *   texgen 纹理坐标 (0.25,0.25) 经 D3DTS_TEXTURE0 的 3 倍缩放与 COUNT2 变换成 (0.75,0.75)，
 *          2x2 四色纹理最近采样取右下角品红；变换不生效时取左上角红。平移在 2 分量纹理坐标上不生效
 *          （测试过 _41/_42 与 _14/_24 两种摆法，都读回红），缩放能证明变换矩阵真的被应用。
 *
 * 每相进场先把上一相的状态复位（光照、雾、镜面、混合、纹理阶段、点尺寸），互不叠加。点精灵相的画面
 * 是窗口中央 64x64 的纯色方块（防闪烁规则允许的边长上限），其余相是中央的小三角形。
 */
#define FF2_FOG_COLOR 0x000000FFul /* 雾色蓝：D3DCOLOR_XRGB(0,0,255)，读回拼包同值 */
#define FF2_FOG_START 0.4f
#define FF2_FOG_END 0.49f
#define FF2_POINT_SIZE 64.0f

enum {
   FF2_TRI = 0,    /* 标准三角形（FVF XYZ|NORMAL|DIFFUSE） */
   FF2_POINT = 1,  /* 64x64 点精灵（FVF XYZ|NORMAL|DIFFUSE） */
   FF2_TRI_TEX = 2, /* 标准三角形（FVF XYZ|DIFFUSE|TEX1） */
};
enum {
   FF2_LIGHT_NONE = 0,
   FF2_LIGHT_DIR = 1,
   FF2_LIGHT_POINT = 2,
   FF2_LIGHT_SPOT = 3,
   FF2_LIGHT_MULTI = 4,
   FF2_LIGHT_SPEC = 5,
};
enum {
   FF2_FOG_NONE = 0,
   FF2_FOG_VERTEX = 1,
   FF2_FOG_TABLE = 2,
};

#define FF2_PHASE_COUNT 8

static const struct {
   const char *name;   /* 相名：打进日志行 */
   int shape;          /* FF2_TRI / FF2_POINT / FF2_TRI_TEX */
   int light;          /* FF2_LIGHT_*：本相开哪几盏灯 */
   int fog;            /* FF2_FOG_*：本相开哪种雾 */
   int textrans;       /* 1 = 开纹理坐标变换 */
   int px, py;         /* 读回内点（三角形的内点或点精灵的中心） */
   unsigned long want; /* 内点期望：B | G<<8 | R<<16（Alpha 不查） */
} g_ff2_phases[FF2_PHASE_COUNT] = {
   { "dir", FF2_TRI, FF2_LIGHT_DIR, FF2_FOG_NONE, 0, 128, 145, 0x0000FF00ul },     /* 绿 */
   { "point", FF2_POINT, FF2_LIGHT_POINT, FF2_FOG_NONE, 0, 128, 128, 0x0000FF00ul }, /* 绿 */
   { "spot", FF2_POINT, FF2_LIGHT_SPOT, FF2_FOG_NONE, 0, 128, 128, 0x0000FF00ul },   /* 绿 */
   { "multi", FF2_POINT, FF2_LIGHT_MULTI, FF2_FOG_NONE, 0, 128, 128, 0x00FFFFFFul }, /* 三灯相加白 */
   { "specular", FF2_POINT, FF2_LIGHT_SPEC, FF2_FOG_NONE, 0, 128, 128, 0x0000FF00ul }, /* 绿 */
   { "vfog", FF2_TRI, FF2_LIGHT_NONE, FF2_FOG_VERTEX, 0, 128, 145, FF2_FOG_COLOR },  /* 蓝 */
   { "tfog", FF2_TRI, FF2_LIGHT_NONE, FF2_FOG_TABLE, 0, 128, 145, FF2_FOG_COLOR },   /* 蓝 */
   { "texgen", FF2_TRI_TEX, FF2_LIGHT_NONE, FF2_FOG_NONE, 1, 128, 145, 0x00FF00FFul }, /* 品红 */
};

/* 一盏灯的最小取值：方向 (0,0,1)（向 +z 行进）、位置原点、衰减恒 1、不做距离截断；
   聚光内/外锥都是 90°（半角 45°），顶点在轴上时聚光因子恒 1。 */
static void
ff2_init_light(D3DLIGHT9 *l, D3DLIGHTTYPE type)
{
   memset(l, 0, sizeof(*l));
   l->Type = type;
   l->Direction.z = 1.0f;
   l->Attenuation0 = 1.0f;
   l->Range = 10.0f; /* 点/聚光灯要非零范围；顶点距离 0.5，范围外才衰减 */
   l->Theta = 1.5707963f;
   l->Phi = 1.5707963f;
   l->Falloff = 1.0f;
}

/* 灯的漫反射色（分量 0 或 1，8 位量化无舍入差） */
static void
ff2_light_diffuse(D3DLIGHT9 *l, float r, float g, float b)
{
   l->Diffuse.r = r;
   l->Diffuse.g = g;
   l->Diffuse.b = b;
   l->Diffuse.a = 1.0f;
}

/* 前置没过时，从第 first 相起全部打 SKIP */
static void
ff2_skip_phases(int first)
{
   char nm[16];
   int k;
   for (k = first; k < FF2_PHASE_COUNT; k++) {
      snprintf(nm, sizeof(nm), "ff2_draw%d", k + 1);
      test_skip(nm);
      snprintf(nm, sizeof(nm), "ff2_read%d", k + 1);
      test_skip(nm);
   }
}

static void
run_ff2(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DTexture9 *tex = NULL;
   HRESULT hr = E_FAIL;
   int i, tex_ok, state_ok;
   D3DCAPS9 caps;
   D3DMATERIAL9 mat;
   D3DMATRIX ident, texmat;
   char draw_nm[16], read_nm[16];

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("ff2_window");
      test_skip("ff2_texobj");
      test_skip("ff2_state");
      ff2_skip_phases(0);
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  ff2: %u adapters, running on adapter %u only\n", n, g_adapter);

   g_step = "ff2_window";
   w = make_probe_window("gpu-win d3d9probe ff2 window", "d3d9probe -ff2");
   if (!w) {
      printf("ERROR: CreateWindowExA for the visible window failed gle=%lu\n", (unsigned long)GetLastError());
   } else {
      D3DPRESENT_PARAMETERS pp;
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      /* COPY：Present 之后后备缓冲内容保留，GetRenderTargetData 读回才有定义（DISCARD 不保证） */
      pp.SwapEffect = D3DSWAPEFFECT_COPY;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_UNKNOWN; /* 窗口模式跟桌面格式 */
      pp.hDeviceWindow = w;
      hr = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev);
      printf("  adapter[%u]: CreateDeviceEx(HAL, copy, visible) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr, (void *)dev);
   }
   test_hr(SUCCEEDED(hr) && dev, "ff2_window", hr);
   if (!dev) {
      if (w) {
         ShowWindow(w, SW_HIDE);
         DestroyWindow(w);
      }
      test_skip("ff2_texobj");
      test_skip("ff2_state");
      ff2_skip_phases(0);
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 能力记录行（不是判据）：板上判读用。最大灯数少于本相用到的 3 盏时多灯相没有意义；
     雾与纹理变换的能力位决定后三相在板上有没有机会通过。 */
   memset(&caps, 0, sizeof(caps));
   hr = d9->lpVtbl->GetDeviceCaps(d9, g_adapter, D3DDEVTYPE_HAL, &caps);
   printf("  ff2: GetDeviceCaps(HAL) hr=0x%08lx max_lights=%lu fog_vertex=%d fog_table=%d texgen=%d "
          "directional=%d positional=%d localviewer=%d max_blend_stages=%lu\n",
          (unsigned long)hr, (unsigned long)caps.MaxActiveLights,
          (int)(caps.RasterCaps & D3DPRASTERCAPS_FOGVERTEX ? 1 : 0),
          (int)(caps.RasterCaps & D3DPRASTERCAPS_FOGTABLE ? 1 : 0),
          (int)(caps.VertexProcessingCaps & D3DVTXPCAPS_TEXGEN ? 1 : 0),
          (int)(caps.VertexProcessingCaps & D3DVTXPCAPS_DIRECTIONALLIGHTS ? 1 : 0),
          (int)(caps.VertexProcessingCaps & D3DVTXPCAPS_POSITIONALLIGHTS ? 1 : 0),
          (int)(caps.VertexProcessingCaps & D3DVTXPCAPS_LOCALVIEWER ? 1 : 0),
          (unsigned long)caps.MaxTextureBlendStages);

   /* 纹理变换相只用一张 2x2 四色纹理：与 -states 点精灵相同 */
   g_step = "ff2_texobj";
   tex_ok = st_make_texture(dev, "ff2", &tex);
   test_result(tex_ok, "ff2_texobj");

   /* 各相公共状态：剔除关、光照与雾先关、混合与 alpha 测试关、纹理阶段 0 直通顶点色、
     单位世界/观察/投影矩阵。逐相再开本相用到的项。 */
   memset(&ident, 0, sizeof(ident));
   ident._11 = ident._22 = ident._33 = ident._44 = 1.0f;
   g_step = "ff2_state";
   {
      const char *step = "cull";
      hr = S_OK;
      ST_TRY("cull", dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE));
      ST_TRY("lighting", dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, FALSE));
      ST_TRY("zenable", dev->lpVtbl->SetRenderState(dev, D3DRS_ZENABLE, FALSE));
      ST_TRY("alphatest", dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHATESTENABLE, FALSE));
      ST_TRY("alphablend", dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE));
      ST_TRY("srgbwrite", dev->lpVtbl->SetRenderState(dev, D3DRS_SRGBWRITEENABLE, FALSE));
      ST_TRY("fogenable", dev->lpVtbl->SetRenderState(dev, D3DRS_FOGENABLE, FALSE));
      ST_TRY("specenable", dev->lpVtbl->SetRenderState(dev, D3DRS_SPECULARENABLE, FALSE));
      ST_TRY("pointscale", dev->lpVtbl->SetRenderState(dev, D3DRS_POINTSCALEENABLE, FALSE));
      ST_TRY("pointsize", dev->lpVtbl->SetRenderState(dev, D3DRS_POINTSIZE, ff_f2d(1.0f)));
      ST_TRY("ambient", dev->lpVtbl->SetRenderState(dev, D3DRS_AMBIENT, 0));
      ST_TRY("diffsrc", dev->lpVtbl->SetRenderState(dev, D3DRS_DIFFUSEMATERIALSOURCE, D3DMCS_COLOR1));
      ST_TRY("specsrc", dev->lpVtbl->SetRenderState(dev, D3DRS_SPECULARMATERIALSOURCE, D3DMCS_MATERIAL));
      ST_TRY("ambsrc", dev->lpVtbl->SetRenderState(dev, D3DRS_AMBIENTMATERIALSOURCE, D3DMCS_MATERIAL));
      ST_TRY("emissrc", dev->lpVtbl->SetRenderState(dev, D3DRS_EMISSIVEMATERIALSOURCE, D3DMCS_MATERIAL));
      ST_TRY("op0", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
      ST_TRY("arg0", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
      ST_TRY("op1", dev->lpVtbl->SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE));
      ST_TRY("tex0", dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)NULL));
      ST_TRY("world", dev->lpVtbl->SetTransform(dev, D3DTS_WORLD, &ident));
      ST_TRY("view", dev->lpVtbl->SetTransform(dev, D3DTS_VIEW, &ident));
      ST_TRY("proj", dev->lpVtbl->SetTransform(dev, D3DTS_PROJECTION, &ident));
      printf("  ff2: common state %s hr=0x%08lx\n", SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
      state_ok = SUCCEEDED(hr);
   }
   test_result(state_ok, "ff2_state");
   if (!state_ok) {
      ff2_skip_phases(0);
      goto cleanup;
   }

   for (i = 0; i < FF2_PHASE_COUNT; i++) {
      const char *step = "begin";
      D3DLIGHT9 l0, l1, l2;
      unsigned long white = 0xFFFFFFFFul;
      int use = g_ff2_phases[i].light;
      int fog = g_ff2_phases[i].fog;

      snprintf(draw_nm, sizeof(draw_nm), "ff2_draw%d", i + 1);
      snprintf(read_nm, sizeof(read_nm), "ff2_read%d", i + 1);
      if (g_ff2_phases[i].textrans && !tex_ok) {
         /* 纹理变换相要 2x2 四色纹理 */
         test_skip(draw_nm);
         test_skip(read_nm);
         continue;
      }

      /* 材质：镜面相只留镜面项；其余相漫反射白，环境/镜面/自发光都是 0 */
      memset(&mat, 0, sizeof(mat));
      if (use == FF2_LIGHT_SPEC) {
         mat.Specular.r = mat.Specular.g = mat.Specular.b = mat.Specular.a = 1.0f;
         mat.Power = 8.0f;
      } else {
         mat.Diffuse.r = mat.Diffuse.g = mat.Diffuse.b = mat.Diffuse.a = 1.0f;
      }

      /* 本相用到的灯：颜色分量只有 0 与 1，N·L、衰减与聚光因子都是 1，读回值不经过舍入 */
      ff2_init_light(&l0, D3DLIGHT_DIRECTIONAL);
      ff2_init_light(&l1, D3DLIGHT_POINT);
      ff2_init_light(&l2, D3DLIGHT_SPOT);
      switch (use) {
      case FF2_LIGHT_DIR:
         ff2_light_diffuse(&l0, 0.0f, 1.0f, 0.0f); /* 绿 */
         break;
      case FF2_LIGHT_POINT:
         l0.Type = D3DLIGHT_POINT;
         ff2_light_diffuse(&l0, 0.0f, 1.0f, 0.0f);
         break;
      case FF2_LIGHT_SPOT:
         l0.Type = D3DLIGHT_SPOT;
         ff2_light_diffuse(&l0, 0.0f, 1.0f, 0.0f);
         break;
      case FF2_LIGHT_MULTI:
         ff2_light_diffuse(&l0, 1.0f, 0.0f, 0.0f); /* 方向红 */
         ff2_light_diffuse(&l1, 0.0f, 1.0f, 0.0f); /* 点绿 */
         ff2_light_diffuse(&l2, 0.0f, 0.0f, 1.0f); /* 聚光蓝 */
         break;
      case FF2_LIGHT_SPEC:
         l0.Specular.r = 0.0f;
         l0.Specular.g = 1.0f;
         l0.Specular.b = 0.0f;
         l0.Specular.a = 1.0f;
         break;
      default:
         break;
      }

      hr = S_OK;
      ST_TRY("begin", dev->lpVtbl->BeginScene(dev));
      ST_TRY("clear", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
      ST_TRY("material", dev->lpVtbl->SetMaterial(dev, &mat));
      ST_TRY("lighting", dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, use != FF2_LIGHT_NONE));
      ST_TRY("specenable", dev->lpVtbl->SetRenderState(dev, D3DRS_SPECULARENABLE, use == FF2_LIGHT_SPEC));
      ST_TRY("fogenable", dev->lpVtbl->SetRenderState(dev, D3DRS_FOGENABLE, fog != FF2_FOG_NONE));
      ST_TRY("fogvertex", dev->lpVtbl->SetRenderState(dev, D3DRS_FOGVERTEXMODE,
                                                      fog == FF2_FOG_VERTEX ? D3DFOG_LINEAR : D3DFOG_NONE));
      ST_TRY("fogtable", dev->lpVtbl->SetRenderState(dev, D3DRS_FOGTABLEMODE,
                                                     fog == FF2_FOG_TABLE ? D3DFOG_LINEAR : D3DFOG_NONE));
      ST_TRY("fogcolor", dev->lpVtbl->SetRenderState(dev, D3DRS_FOGCOLOR, FF2_FOG_COLOR));
      ST_TRY("fogstart", dev->lpVtbl->SetRenderState(dev, D3DRS_FOGSTART, ff_f2d(FF2_FOG_START)));
      ST_TRY("fogend", dev->lpVtbl->SetRenderState(dev, D3DRS_FOGEND, ff_f2d(FF2_FOG_END)));
      if (use == FF2_LIGHT_MULTI) {
         ST_TRY("setlight0", dev->lpVtbl->SetLight(dev, 0, &l0));
         ST_TRY("setlight1", dev->lpVtbl->SetLight(dev, 1, &l1));
         ST_TRY("setlight2", dev->lpVtbl->SetLight(dev, 2, &l2));
         ST_TRY("light0", dev->lpVtbl->LightEnable(dev, 0, TRUE));
         ST_TRY("light1", dev->lpVtbl->LightEnable(dev, 1, TRUE));
         ST_TRY("light2", dev->lpVtbl->LightEnable(dev, 2, TRUE));
      } else if (use != FF2_LIGHT_NONE) {
         ST_TRY("setlight0", dev->lpVtbl->SetLight(dev, 0, &l0));
         ST_TRY("light0", dev->lpVtbl->LightEnable(dev, 0, TRUE));
         ST_TRY("light1", dev->lpVtbl->LightEnable(dev, 1, FALSE));
         ST_TRY("light2", dev->lpVtbl->LightEnable(dev, 2, FALSE));
      } else {
         ST_TRY("light0", dev->lpVtbl->LightEnable(dev, 0, FALSE));
         ST_TRY("light1", dev->lpVtbl->LightEnable(dev, 1, FALSE));
         ST_TRY("light2", dev->lpVtbl->LightEnable(dev, 2, FALSE));
      }

      if (g_ff2_phases[i].shape == FF2_TRI_TEX) {
         /* 纹理变换相：UV 全 (0.25,0.25)，矩阵 3 倍缩放 → (0.75,0.75)，取右下角纹素 */
         float tv[3][6];
         int v;
         texmat = ident;
         texmat._11 = 3.0f;
         texmat._22 = 3.0f;
         ST_TRY("texop", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_MODULATE));
         ST_TRY("texarg1", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE));
         ST_TRY("texarg2", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE));
         ST_TRY("texture", dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)tex));
         ST_TRY("minf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT));
         ST_TRY("magf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT));
         ST_TRY("mipf", dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE));
         ST_TRY("texflags", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_COUNT2));
         ST_TRY("texmat", dev->lpVtbl->SetTransform(dev, D3DTS_TEXTURE0, &texmat));
         ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1));
         for (v = 0; v < 3; v++) {
            tv[v][0] = g_ff_pos[v][0];
            tv[v][1] = g_ff_pos[v][1];
            tv[v][2] = g_ff_pos[v][2];
            memcpy(&tv[v][3], &white, sizeof(DWORD));
            tv[v][4] = 0.25f;
            tv[v][5] = 0.25f;
         }
         ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, tv, 6 * sizeof(float)));
      } else if (g_ff2_phases[i].shape == FF2_POINT) {
         /* 点精灵相：一个顶点在屏幕中央 (0,0,0.5)，点尺寸 64 像素 */
         float pv[9];
         pv[0] = 0.0f;
         pv[1] = 0.0f;
         pv[2] = 0.5f;
         pv[3] = 0.0f;
         pv[4] = 0.0f;
         pv[5] = -1.0f; /* 法线朝相机，N·L = 1 */
         memcpy(&pv[6], &white, sizeof(DWORD));
         ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE));
         ST_TRY("pointsize", dev->lpVtbl->SetRenderState(dev, D3DRS_POINTSIZE, ff_f2d(FF2_POINT_SIZE)));
         ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_POINTLIST, 1, pv, 9 * sizeof(float)));
      } else {
         /* 三角形相：与 -ff 同一位置的三角形，法线全 (0,0,-1) */
         float verts[3][9];
         int v;
         for (v = 0; v < 3; v++) {
            verts[v][0] = g_ff_pos[v][0];
            verts[v][1] = g_ff_pos[v][1];
            verts[v][2] = g_ff_pos[v][2];
            verts[v][3] = 0.0f;
            verts[v][4] = 0.0f;
            verts[v][5] = -1.0f;
            memcpy(&verts[v][6], &white, sizeof(DWORD));
         }
         ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_NORMAL | D3DFVF_DIFFUSE));
         ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, verts, 9 * sizeof(float)));
      }
      ST_TRY("end", dev->lpVtbl->EndScene(dev));
      ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
      printf("  ff2[%d] %s: shape=%s light=%d fog=%d draw/end/present %s hr=0x%08lx\n", i,
             g_ff2_phases[i].name,
             g_ff2_phases[i].shape == FF2_POINT ? "point" : (g_ff2_phases[i].shape == FF2_TRI_TEX ? "tri-tex" : "tri"),
             use, fog, SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
      test_hr(SUCCEEDED(hr), draw_nm, hr);

      /* 防闪烁：每幅画面保持约 1.1 秒（至少 1 秒），期间没有别的变化；Linkr 截图在这 1.1 秒里做 */
      g_step = "ff2_hold";
      pump_for_ms(TRI_HOLD_MS);

      g_step = "ff2_read";
      {
         st_pt pts[2];
         unsigned long got[2] = { 0, 0 };
         HRESULT last = E_FAIL;
         int got_all, match;
         pts[0].x = g_ff2_phases[i].px;
         pts[0].y = g_ff2_phases[i].py;
         pts[0].want = g_ff2_phases[i].want;
         pts[1].x = TRI_OUT_X;
         pts[1].y = TRI_OUT_Y;
         pts[1].want = TRI_BG;
         got_all = st_read_points(dev, pts, 2, got, &last);
         match = got_all && got[0] == pts[0].want && got[1] == TRI_BG;
         printf("  ff2_read[%d] %s: (%d,%d) got=0x%08lx want=0x%08lx (%d,%d) got=0x%08lx want=0x%08lx match=%s\n",
                i, g_ff2_phases[i].name, pts[0].x, pts[0].y, got[0], pts[0].want, pts[1].x, pts[1].y, got[1],
                TRI_BG, match ? "yes" : "no");
         if (!match && !got_all)
            printf("  ff2_read[%d]: API failure hr=0x%08lx\n", i, (unsigned long)last);
         test_result(match, read_nm);
      }
   }

cleanup:
   /* 先隐藏再释放设备，窗口不会在销毁瞬间闪回别的颜色（-clear 同款顺序） */
   if (w)
      ShowWindow(w, SW_HIDE);
   if (tex)
      tex->lpVtbl->Release(tex);
   if (dev)
      dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -const：整数常量控制的循环、布尔常量的分支、流频率实例化、用户内存顶点绘制、多流 -------------
 * 六相各一幅静止画面，每幅 Present 后保持约 1.1 秒并读回比对。着色器全部是预编译的 vs_3_0/ps_3_0
 * 字节码，源与编译命令写在各数组上：
 *   loop       vs_3_0 用 `rep i0` 循环 4 次，每次把 c0（0.25）加到颜色上；i0 经 SetVertexShaderConstantI
 *              设成 4，读回白色。整数常量没送到或循环不执行时读回黑色。绘制走 DrawPrimitiveUP（用户内存）。
 *   branch     ps_3_0 用 `if b0` 选红或绿；同一帧先设 b0=FALSE 画左三角（绿），再设 b0=TRUE 画右三角
 *              （红），读回左绿右红。布尔常量没送到时两处都走 false 分支（绿）。
 *   instanced  vs_3_0 把 stream 1 的实例数据（x 偏移与颜色）加到 stream 0 的位置上；
 *              SetStreamSourceFreq(0, INDEXEDDATA|2)、SetStreamSourceFreq(1, INSTANCEDATA|1) 后
 *              DrawIndexedPrimitive 画 2 个实例，左实例绿、右实例黄。实例数或分频不对时两实例同位置、
 *              同色或只画一个。
 *   up         vs_3_0 输出 c0 的颜色，DrawPrimitiveUP 画一个三角（stream 0 在用户内存），读回青色。
 *   multistream 两条流：stream 0 位置、stream 1 颜色，DrawPrimitive 画三角，读回黄色。
 *   upindexed  DrawIndexedPrimitiveUP 画三角（位置与颜色都在 stream 0 的用户内存里，步距 28 字节），
 *              读回黄色。走绘制 2 号入口。D3D9 的 DrawPrimitiveUP/UP 系列只支持单流（SDK 文档：
 *              "supports only a single vertex stream"，声明引用 stream 1 是无效的），所以这一相不绑第二流；
 *              多流由 multistream 相单独测。
 *
 * 各点期望值（24 位拼包 0x00RRGGBB，外点一律深灰底 0x00404040）：白 0x00FFFFFF、绿 0x0000FF00、
 * 红 0x00FF0000、黄 0x00FFFF00、青 0x0000FFFF。颜色分量只有 0 与 1 或 0.25 的四倍，8 位量化无舍入差。
 */

/* 循环着色器：vs_3_0。源（tmp 里的 const_loop_vs.hlsl）：
 *   int4 iCount : register(i0); float4 cStep : register(c0);
 *   struct VS_OUT { float4 pos : POSITION; float4 color : COLOR0; };
 *   VS_OUT VSMain(float4 pos : POSITION) {
 *       VS_OUT o; float4 c = 0;
 *       for (int k = 0; k < iCount.x; k++) c += cStep;
 *       o.pos = pos; o.color = c; return o;
 *   }
 * 编译：fxc /nologo /T vs_3_0 /E VSMain /Fh const_loop_vs.h const_loop_vs.hlsl
 * 反汇编：def c1,0,0,0,0; dcl_position v0; dcl_position o0; dcl_color o1; mov r0,c1.x;
 *         rep i0; add r0,r0,c0; endrep; mov o1,r0; mov o0,v0。rep 的次数来自整数常量 i0.x。 */
static const DWORD g_cn_loop_vs[] = {
   0xfffe0300, 0x002afffe, 0x42415443, 0x0000001c, 0x0000007b, 0xfffe0300,
   0x00000002, 0x0000001c, 0x00000100, 0x00000074, 0x00000044, 0x00000002,
   0x00020001, 0x0000004c, 0x00000000, 0x0000005c, 0x00000001, 0x00020001,
   0x00000064, 0x00000000, 0x65745363, 0xabab0070, 0x00030001, 0x00040001,
   0x00000001, 0x00000000, 0x756f4369, 0xab00746e, 0x00020001, 0x00040001,
   0x00000001, 0x00000000, 0x335f7376, 0x4d00305f, 0x6f726369, 0x74666f73,
   0x29522820, 0x534c4820, 0x6853204c, 0x72656461, 0x6d6f4320, 0x656c6970,
   0x30312072, 0xab00312e, 0x05000051, 0xa00f0001, 0x00000000, 0x00000000,
   0x00000000, 0x00000000, 0x0200001f, 0x80000000, 0x900f0000, 0x0200001f,
   0x80000000, 0xe00f0000, 0x0200001f, 0x8000000a, 0xe00f0001, 0x02000001,
   0x800f0000, 0xa0000001, 0x01000026, 0xf0e40000, 0x03000002, 0x800f0000,
   0x80e40000, 0xa0e40000, 0x00000027, 0x02000001, 0xe00f0001, 0x80e40000,
   0x02000001, 0xe00f0000, 0x90e40000, 0x0000ffff,
};

/* 布尔分支着色器：ps_3_0。源（tmp 里的 const_branch_ps.asm）：
 *   ps_3_0
 *   def c0, 1.0, 0.0, 0.0, 1.0    ; 红
 *   def c1, 0.0, 1.0, 0.0, 1.0    ; 绿
 *   if b0
 *     mov oC0, c0
 *   else
 *     mov oC0, c1
 *   endif
 * 手写字节码的原因：fxc 不把 HLSL 的 bool 放进 b 寄存器——ps_2_0 回 X4509，ps_3_0 把 bool 落在 c 寄存器
 * 用 cmp 分支；这里要测的正是布尔常量寄存器。字节码用 D3DXAssembleShader 汇编上面这段 asm 后逐 DWORD
 * 抄来（`if b0` 的源令牌 0xE0E40800：31 位置 1、寄存器类型 CONSTBOOL=14、号 0、不改写 swizzle）。 */
static const DWORD g_cn_branch_ps[] = {
   0xffff0300, 0x05000051, 0xa00f0000, 0x3f800000, 0x00000000, 0x00000000,
   0x3f800000, 0x05000051, 0xa00f0001, 0x00000000, 0x3f800000, 0x00000000,
   0x3f800000, 0x01000028, 0xe0e40800, 0x02000001, 0x800f0800, 0xa0e40000,
   0x0000002a, 0x02000001, 0x800f0800, 0xa0e40001, 0x0000002b, 0x0000ffff,
};

/* 实例化着色器：vs_3_0。源（tmp 里的 const_inst_vs.hlsl）：
 *   VS_OUT VSMain(float4 pos : POSITION, float4 inst : TEXCOORD0) {
 *       VS_OUT o;
 *       o.pos = float4(pos.x + inst.x, pos.y, pos.z, 1.0f);
 *       o.color = float4(inst.y, inst.z, inst.w, 1.0f);
 *       return o;
 *   }
 * 编译：fxc /nologo /T vs_3_0 /E VSMain /Fh const_inst_vs.h const_inst_vs.hlsl
 * 反汇编：dcl_position v0; dcl_texcoord v1; ... o0.x = v1.x + v0.x; o0.yzw = v0; o1 = v1.yzw。 */
static const DWORD g_cn_inst_vs[] = {
   0xfffe0300, 0x0014fffe, 0x42415443, 0x0000001c, 0x00000023, 0xfffe0300,
   0x00000000, 0x00000000, 0x00000100, 0x0000001c, 0x335f7376, 0x4d00305f,
   0x6f726369, 0x74666f73, 0x29522820, 0x534c4820, 0x6853204c, 0x72656461,
   0x6d6f4320, 0x656c6970, 0x30312072, 0xab00312e, 0x05000051, 0xa00f0000,
   0x3f800000, 0x00000000, 0x00000000, 0x00000000, 0x0200001f, 0x80000000,
   0x900f0000, 0x0200001f, 0x80000005, 0x900f0001, 0x0200001f, 0x80000000,
   0xe00f0000, 0x0200001f, 0x8000000a, 0xe00f0001, 0x02000001, 0x80010000,
   0x90000001, 0x03000002, 0xe0010000, 0x80000000, 0x90000000, 0x04000004,
   0xe00e0000, 0x90640000, 0xa0400000, 0xa0140000, 0x04000004, 0xe00f0001,
   0x90790001, 0xa0400000, 0xa0150000, 0x0000ffff,
};

/* 固定颜色着色器：vs_3_0（用户内存顶点相用）。源（tmp 里的 const_color_vs.hlsl）：
 *   float4 cColor : register(c0);
 *   VS_OUT VSMain(float4 pos : POSITION) { VS_OUT o; o.pos = pos; o.color = cColor; return o; }
 * 编译：fxc /nologo /T vs_3_0 /E VSMain /Fh const_color_vs.h const_color_vs.hlsl
 * 反汇编：dcl_position v0; dcl_position o0; dcl_color o1; mov o0,v0; mov o1,c0。 */
static const DWORD g_cn_color_vs[] = {
   0xfffe0300, 0x001ffffe, 0x42415443, 0x0000001c, 0x0000004f, 0xfffe0300,
   0x00000001, 0x0000001c, 0x00000100, 0x00000048, 0x00000030, 0x00000002,
   0x00020001, 0x00000038, 0x00000000, 0x6c6f4363, 0xab00726f, 0x00030001,
   0x00040001, 0x00000001, 0x00000000, 0x335f7376, 0x4d00305f, 0x6f726369,
   0x74666f73, 0x29522820, 0x534c4820, 0x6853204c, 0x72656461, 0x6d6f4320,
   0x656c6970, 0x30312072, 0xab00312e, 0x0200001f, 0x80000000, 0x900f0000,
   0x0200001f, 0x80000000, 0xe00f0000, 0x0200001f, 0x8000000a, 0xe00f0001,
   0x02000001, 0xe00f0000, 0x90e40000, 0x02000001, 0xe00f0001, 0xa0e40000,
   0x0000ffff,
};

/* 两路流着色器：vs_3_0（多流相与索引用户内存相用）。源（tmp 里的 const_two_stream_vs.hlsl）：
 *   VS_OUT VSMain(float4 pos : POSITION, float4 color : COLOR0) {
 *       VS_OUT o; o.pos = pos; o.color = color; return o;
 *   }
 * 编译：fxc /nologo /T vs_3_0 /E VSMain /Fh const_two_stream_vs.h const_two_stream_vs.hlsl
 * 反汇编：dcl_position v0; dcl_color v1; dcl_position o0; dcl_color o1; mov o0,v0; mov o1,v1。
 * dcl_color 的输入是 v1：多流相由 stream 1 的 COLOR 元素喂它，索引用户内存相由同一 stream 0 的
 * 第二个元素（偏移 12）喂它。 */
static const DWORD g_cn_two_stream_vs[] = {
   0xfffe0300, 0x0014fffe, 0x42415443, 0x0000001c, 0x00000023, 0xfffe0300,
   0x00000000, 0x00000000, 0x00000100, 0x0000001c, 0x335f7376, 0x4d00305f,
   0x6f726369, 0x74666f73, 0x29522820, 0x534c4820, 0x6853204c, 0x72656461,
   0x6d6f4320, 0x656c6970, 0x30312072, 0xab00312e, 0x0200001f, 0x80000000,
   0x900f0000, 0x0200001f, 0x8000000a, 0x900f0001, 0x0200001f, 0x80000000,
   0xe00f0000, 0x0200001f, 0x8000000a, 0xe00f0001, 0x02000001, 0xe00f0000,
   0x90e40000, 0x02000001, 0xe00f0001, 0x90e40001, 0x0000ffff,
};

/* 顶点声明：位置流（用户内存相与循环相）、位置＋实例数据（TEXCOORD0 在 stream 1）、
   位置＋颜色（多流相 COLOR 在 stream 1；索引用户内存相两个元素都在 stream 0，颜色偏移 12）。 */
static const D3DVERTEXELEMENT9 g_cn_pos_decl[] = {
   { 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
   D3DDECL_END()
};
static const D3DVERTEXELEMENT9 g_cn_inst_decl[] = {
   { 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
   { 1, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_TEXCOORD, 0 },
   D3DDECL_END()
};
static const D3DVERTEXELEMENT9 g_cn_color_decl[] = {
   { 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
   { 1, 0, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
   D3DDECL_END()
};
static const D3DVERTEXELEMENT9 g_cn_poscolor_decl[] = {
   { 0, 0, D3DDECLTYPE_FLOAT3, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_POSITION, 0 },
   { 0, 12, D3DDECLTYPE_FLOAT4, D3DDECLMETHOD_DEFAULT, D3DDECLUSAGE_COLOR, 0 },
   D3DDECL_END()
};

/* 六相的读回点与期望值（24 位拼包 0x00RRGGBB） */
static const st_pt g_cn_loop_pts[2] = { { 128, 145, 0x00FFFFFFul }, /* 4 x 0.25 白 */
                                        { 24, 40, TRI_BG } };
static const st_pt g_cn_branch_pts[2] = { { 64, 145, 0x0000FF00ul },  /* b0=FALSE：绿 */
                                          { 192, 145, 0x00FF0000ul } }; /* b0=TRUE：红 */
static const st_pt g_cn_inst_pts[2] = { { 64, 145, 0x0000FF00ul },   /* 实例 0：左移 64 像素，绿 */
                                        { 192, 145, 0x00FFFF00ul } }; /* 实例 1：右移 64 像素，黄 */
static const st_pt g_cn_up_pts[2] = { { 128, 145, 0x0000FFFFul },    /* c0 青 */
                                      { 24, 40, TRI_BG } };
static const st_pt g_cn_multi_pts[2] = { { 128, 145, 0x00FFFF00ul }, /* stream 1 的颜色黄 */
                                         { 24, 40, TRI_BG } };
static const st_pt g_cn_upidx_pts[2] = { { 128, 145, 0x00FFFF00ul }, /* stream 0 用户内存里的颜色黄 */
                                           { 24, 40, TRI_BG } };

/* 前置没过时，从第 from 相起（1 起）全部打 SKIP */
static void
cn_skip_phases(int from)
{
   char nm[16];
   int k;
   for (k = from; k <= 6; k++) {
      snprintf(nm, sizeof(nm), "cn_draw%d", k);
      test_skip(nm);
      snprintf(nm, sizeof(nm), "cn_read%d", k);
      test_skip(nm);
   }
}

static void
run_const(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DVertexShader9 *vs_loop = NULL, *vs_inst = NULL, *vs_color = NULL, *vs_two = NULL;
   IDirect3DPixelShader9 *ps_branch = NULL;
   IDirect3DVertexDeclaration9 *decl_pos = NULL, *decl_inst = NULL, *decl_color = NULL, *decl_poscolor = NULL;
   IDirect3DVertexBuffer9 *vb_pos = NULL, *vb_inst = NULL, *vb_color = NULL;
   IDirect3DIndexBuffer9 *ib = NULL;
   HRESULT hr = E_FAIL;
   int shaders_ok, decls_ok, buffers_ok, state_ok;
   D3DCAPS9 caps;
   D3DMATRIX ident;
   char draw_nm[16], read_nm[16];
   int i;

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("cn_window");
      test_skip("cn_shaders");
      test_skip("cn_decl");
      test_skip("cn_buffers");
      test_skip("cn_state");
      cn_skip_phases(1);
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  const: %u adapters, running on adapter %u only\n", n, g_adapter);

   g_step = "cn_window";
   w = make_probe_window("gpu-win d3d9probe const window", "d3d9probe -const");
   if (!w) {
      printf("ERROR: CreateWindowExA for the visible window failed gle=%lu\n", (unsigned long)GetLastError());
   } else {
      D3DPRESENT_PARAMETERS pp;
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      /* COPY：Present 之后后备缓冲内容保留，GetRenderTargetData 读回才有定义（DISCARD 不保证） */
      pp.SwapEffect = D3DSWAPEFFECT_COPY;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_UNKNOWN; /* 窗口模式跟桌面格式 */
      pp.hDeviceWindow = w;
      hr = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev);
      printf("  adapter[%u]: CreateDeviceEx(HAL, copy, visible) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr, (void *)dev);
   }
   test_hr(SUCCEEDED(hr) && dev, "cn_window", hr);
   if (!dev) {
      if (w) {
         ShowWindow(w, SW_HIDE);
         DestroyWindow(w);
      }
      test_skip("cn_shaders");
      test_skip("cn_decl");
      test_skip("cn_buffers");
      test_skip("cn_state");
      cn_skip_phases(1);
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 版本与流上限记录行（不是判据）：五个着色器都是 vs_3_0/ps_3_0，板上先看这两项够不够 */
   memset(&caps, 0, sizeof(caps));
   hr = d9->lpVtbl->GetDeviceCaps(d9, g_adapter, D3DDEVTYPE_HAL, &caps);
   printf("  const: GetDeviceCaps(HAL) hr=0x%08lx vs=0x%08lx ps=0x%08lx max_vs_const=%lu max_streams=%lu\n",
          (unsigned long)hr, (unsigned long)caps.VertexShaderVersion, (unsigned long)caps.PixelShaderVersion,
          (unsigned long)caps.MaxVertexShaderConst, (unsigned long)caps.MaxStreams);

   /* 五份着色器与三个顶点声明 */
   g_step = "cn_shaders";
   {
      HRESULT s1 = dev->lpVtbl->CreateVertexShader(dev, g_cn_loop_vs, &vs_loop);
      HRESULT s2 = SUCCEEDED(s1) ? dev->lpVtbl->CreatePixelShader(dev, g_cn_branch_ps, &ps_branch) : s1;
      HRESULT s3 = SUCCEEDED(s2) ? dev->lpVtbl->CreateVertexShader(dev, g_cn_inst_vs, &vs_inst) : s2;
      HRESULT s4 = SUCCEEDED(s3) ? dev->lpVtbl->CreateVertexShader(dev, g_cn_color_vs, &vs_color) : s3;
      HRESULT s5 = SUCCEEDED(s4) ? dev->lpVtbl->CreateVertexShader(dev, g_cn_two_stream_vs, &vs_two) : s4;
      printf("  const: CreateVertexShader loop/ps branch/inst/color/two = 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
             (unsigned long)s1, (unsigned long)s2, (unsigned long)s3, (unsigned long)s4, (unsigned long)s5);
      shaders_ok = SUCCEEDED(s5);
   }
   test_result(shaders_ok, "cn_shaders");

   g_step = "cn_decl";
   {
      HRESULT d1 = dev->lpVtbl->CreateVertexDeclaration(dev, g_cn_pos_decl, &decl_pos);
      HRESULT d2 = SUCCEEDED(d1) ? dev->lpVtbl->CreateVertexDeclaration(dev, g_cn_inst_decl, &decl_inst) : d1;
      HRESULT d3 = SUCCEEDED(d2) ? dev->lpVtbl->CreateVertexDeclaration(dev, g_cn_color_decl, &decl_color) : d2;
      HRESULT d4 = SUCCEEDED(d3) ? dev->lpVtbl->CreateVertexDeclaration(dev, g_cn_poscolor_decl, &decl_poscolor) : d3;
      printf("  const: CreateVertexDeclaration pos/inst/color/poscolor = 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
             (unsigned long)d1, (unsigned long)d2, (unsigned long)d3, (unsigned long)d4);
      decls_ok = SUCCEEDED(d4);
   }
   test_result(decls_ok, "cn_decl");

   /* 位置缓冲、实例缓冲、颜色缓冲与索引缓冲。全部 DEFAULT+DYNAMIC+WRITEONLY，锁了填一次 */
   g_step = "cn_buffers";
   {
      HRESULT b1 = dev->lpVtbl->CreateVertexBuffer(dev, 3 * 3 * sizeof(float),
                                                   D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC, 0, D3DPOOL_DEFAULT,
                                                   &vb_pos, NULL);
      HRESULT b2 = SUCCEEDED(b1) ? dev->lpVtbl->CreateVertexBuffer(dev, 2 * 4 * sizeof(float),
                                                                  D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC, 0,
                                                                  D3DPOOL_DEFAULT, &vb_inst, NULL)
                                 : b1;
      HRESULT b3 = SUCCEEDED(b2) ? dev->lpVtbl->CreateVertexBuffer(dev, 3 * 4 * sizeof(float),
                                                                  D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC, 0,
                                                                  D3DPOOL_DEFAULT, &vb_color, NULL)
                                 : b2;
      HRESULT b4 = SUCCEEDED(b3) ? dev->lpVtbl->CreateIndexBuffer(dev, 3 * sizeof(WORD),
                                                                 D3DUSAGE_WRITEONLY | D3DUSAGE_DYNAMIC,
                                                                 D3DFMT_INDEX16, D3DPOOL_DEFAULT, &ib, NULL)
                                 : b3;
      int filled = 0;
      if (SUCCEEDED(b4)) {
         void *p = NULL;
         HRESULT l1 = vb_pos->lpVtbl->Lock(vb_pos, 0, 0, &p, 0);
         if (SUCCEEDED(l1)) {
            memcpy(p, g_ff_pos, sizeof(g_ff_pos));
            l1 = vb_pos->lpVtbl->Unlock(vb_pos);
         }
         HRESULT l2 = SUCCEEDED(l1) ? vb_inst->lpVtbl->Lock(vb_inst, 0, 0, &p, 0) : l1;
         if (SUCCEEDED(l2)) {
            float inst[2][4] = { { -0.5f, 0.0f, 1.0f, 0.0f }, /* 左 64 像素，绿 */
                                 { 0.5f, 1.0f, 1.0f, 0.0f } }; /* 右 64 像素，黄 */
            memcpy(p, inst, sizeof(inst));
            l2 = vb_inst->lpVtbl->Unlock(vb_inst);
         }
         HRESULT l3 = SUCCEEDED(l2) ? vb_color->lpVtbl->Lock(vb_color, 0, 0, &p, 0) : l2;
         if (SUCCEEDED(l3)) {
            float col[3][4] = { { 1.0f, 1.0f, 0.0f, 1.0f }, /* 三个顶点同黄 */
                                { 1.0f, 1.0f, 0.0f, 1.0f },
                                { 1.0f, 1.0f, 0.0f, 1.0f } };
            memcpy(p, col, sizeof(col));
            l3 = vb_color->lpVtbl->Unlock(vb_color);
         }
         HRESULT l4 = SUCCEEDED(l3) ? ib->lpVtbl->Lock(ib, 0, 0, &p, 0) : l3;
         if (SUCCEEDED(l4)) {
            static const WORD idx[3] = { 0, 1, 2 };
            memcpy(p, idx, sizeof(idx));
            l4 = ib->lpVtbl->Unlock(ib);
         }
         filled = SUCCEEDED(l4);
         printf("  const: buffer create/lock/fill = 0x%08lx 0x%08lx 0x%08lx 0x%08lx fill=%s\n",
                (unsigned long)b1, (unsigned long)b2, (unsigned long)b3, (unsigned long)b4,
                filled ? "ok" : "failed");
      } else {
         printf("  const: buffer create/lock/fill = 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n", (unsigned long)b1,
                (unsigned long)b2, (unsigned long)b3, (unsigned long)b4);
      }
      buffers_ok = SUCCEEDED(b4) && filled;
   }
   test_result(buffers_ok, "cn_buffers");

   /* 各相公共状态：剔除关、光照关、深度/alpha/混合/sRGB 关，纹理阶段 0 直通顶点色 */
   memset(&ident, 0, sizeof(ident));
   ident._11 = ident._22 = ident._33 = ident._44 = 1.0f;
   g_step = "cn_state";
   {
      const char *step = "cull";
      hr = S_OK;
      ST_TRY("cull", dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE));
      ST_TRY("lighting", dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, FALSE));
      ST_TRY("zenable", dev->lpVtbl->SetRenderState(dev, D3DRS_ZENABLE, FALSE));
      ST_TRY("alphatest", dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHATESTENABLE, FALSE));
      ST_TRY("alphablend", dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE));
      ST_TRY("srgbwrite", dev->lpVtbl->SetRenderState(dev, D3DRS_SRGBWRITEENABLE, FALSE));
      ST_TRY("fogenable", dev->lpVtbl->SetRenderState(dev, D3DRS_FOGENABLE, FALSE));
      ST_TRY("op0", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
      ST_TRY("arg0", dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
      ST_TRY("op1", dev->lpVtbl->SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE));
      ST_TRY("tex0", dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)NULL));
      ST_TRY("world", dev->lpVtbl->SetTransform(dev, D3DTS_WORLD, &ident));
      ST_TRY("view", dev->lpVtbl->SetTransform(dev, D3DTS_VIEW, &ident));
      ST_TRY("proj", dev->lpVtbl->SetTransform(dev, D3DTS_PROJECTION, &ident));
      printf("  const: common state %s hr=0x%08lx\n", SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
      state_ok = SUCCEEDED(hr);
   }
   test_result(state_ok, "cn_state");
   if (!state_ok) {
      cn_skip_phases(1);
      goto cleanup;
   }

   for (i = 1; i <= 6; i++) {
      const char *step = "begin";
      const st_pt *pts = NULL;
      int dep_ok = 1;
      snprintf(draw_nm, sizeof(draw_nm), "cn_draw%d", i);
      snprintf(read_nm, sizeof(read_nm), "cn_read%d", i);

      if (!shaders_ok)
         dep_ok = 0;
      if ((i == 1 || i == 3 || i == 4 || i == 5 || i == 6) && !decls_ok)
         dep_ok = 0;
      if ((i == 3 || i == 5) && !buffers_ok)
         dep_ok = 0;
      if (!dep_ok) {
         test_skip(draw_nm);
         test_skip(read_nm);
         continue;
      }

      hr = S_OK;
      ST_TRY("begin", dev->lpVtbl->BeginScene(dev));
      ST_TRY("clear", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0));
      if (i == 1) {
         /* 整数常量循环：i0.x=4，c0=(0.25,0.25,0.25,0)；rep 执行 4 次得白 */
         static const int ivec[4] = { 4, 0, 0, 0 };
         static const float cstep[4] = { 0.25f, 0.25f, 0.25f, 0.0f };
         pts = g_cn_loop_pts;
         ST_TRY("ps", dev->lpVtbl->SetPixelShader(dev, NULL));
         ST_TRY("vs", dev->lpVtbl->SetVertexShader(dev, vs_loop));
         ST_TRY("decl", dev->lpVtbl->SetVertexDeclaration(dev, decl_pos));
         ST_TRY("ci", dev->lpVtbl->SetVertexShaderConstantI(dev, 0, ivec, 1));
         ST_TRY("cf", dev->lpVtbl->SetVertexShaderConstantF(dev, 0, cstep, 1));
         ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, g_ff_pos, 3 * sizeof(float)));
      } else if (i == 2) {
         /* 布尔常量分支：同一帧左三角 b0=FALSE（绿）、右三角 b0=TRUE（红） */
         BOOL bval = FALSE;
         float lv[3][4], rv[3][4];
         pts = g_cn_branch_pts;
         /* 顶点位置按 -tri 的三个像素点各减/加 64：左下、右下、顶点 */
         st_vert_xy(lv[0], 72.0f - 64.0f, 180.0f, 0.5f, 0xFFFFFFFFul);
         st_vert_xy(lv[1], 184.0f - 64.0f, 180.0f, 0.5f, 0xFFFFFFFFul);
         st_vert_xy(lv[2], 128.0f - 64.0f, 76.0f, 0.5f, 0xFFFFFFFFul);
         st_vert_xy(rv[0], 72.0f + 64.0f, 180.0f, 0.5f, 0xFFFFFFFFul);
         st_vert_xy(rv[1], 184.0f + 64.0f, 180.0f, 0.5f, 0xFFFFFFFFul);
         st_vert_xy(rv[2], 128.0f + 64.0f, 76.0f, 0.5f, 0xFFFFFFFFul);
         ST_TRY("vs", dev->lpVtbl->SetVertexShader(dev, NULL));
         ST_TRY("ps", dev->lpVtbl->SetPixelShader(dev, ps_branch));
         ST_TRY("fvf", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
         ST_TRY("cb0", dev->lpVtbl->SetPixelShaderConstantB(dev, 0, &bval, 1));
         ST_TRY("draw0", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, lv, 4 * sizeof(float)));
         bval = TRUE;
         ST_TRY("cb1", dev->lpVtbl->SetPixelShaderConstantB(dev, 0, &bval, 1));
         ST_TRY("draw1", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, rv, 4 * sizeof(float)));
      } else if (i == 3) {
         /* 流频率实例化：stream 0 索引数据、stream 1 实例数据，2 个实例 */
         pts = g_cn_inst_pts;
         ST_TRY("ps", dev->lpVtbl->SetPixelShader(dev, NULL));
         ST_TRY("vs", dev->lpVtbl->SetVertexShader(dev, vs_inst));
         ST_TRY("decl", dev->lpVtbl->SetVertexDeclaration(dev, decl_inst));
         ST_TRY("stream0", dev->lpVtbl->SetStreamSource(dev, 0, vb_pos, 0, 3 * sizeof(float)));
         ST_TRY("stream1", dev->lpVtbl->SetStreamSource(dev, 1, vb_inst, 0, 4 * sizeof(float)));
         ST_TRY("freq0", dev->lpVtbl->SetStreamSourceFreq(dev, 0, D3DSTREAMSOURCE_INDEXEDDATA | 2));
         ST_TRY("freq1", dev->lpVtbl->SetStreamSourceFreq(dev, 1, D3DSTREAMSOURCE_INSTANCEDATA | 1));
         ST_TRY("indices", dev->lpVtbl->SetIndices(dev, ib));
         ST_TRY("draw", dev->lpVtbl->DrawIndexedPrimitive(dev, D3DPT_TRIANGLELIST, 0, 0, 3, 0, 1));
         /* 复位流频率与 stream 1，后面的相不受影响 */
         dev->lpVtbl->SetStreamSourceFreq(dev, 0, 1);
         dev->lpVtbl->SetStreamSourceFreq(dev, 1, 1);
         dev->lpVtbl->SetStreamSource(dev, 1, NULL, 0, 0);
         dev->lpVtbl->SetIndices(dev, NULL);
      } else if (i == 4) {
         /* 用户内存顶点：DrawPrimitiveUP，颜色来自 c0 青 */
         static const float cyan[4] = { 0.0f, 1.0f, 1.0f, 1.0f };
         pts = g_cn_up_pts;
         ST_TRY("ps", dev->lpVtbl->SetPixelShader(dev, NULL));
         ST_TRY("vs", dev->lpVtbl->SetVertexShader(dev, vs_color));
         ST_TRY("decl", dev->lpVtbl->SetVertexDeclaration(dev, decl_pos));
         ST_TRY("cf", dev->lpVtbl->SetVertexShaderConstantF(dev, 0, cyan, 1));
         ST_TRY("draw", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, g_ff_pos, 3 * sizeof(float)));
      } else if (i == 5) {
         /* 多流：stream 0 位置、stream 1 颜色（D3DDECLUSAGE_COLOR），DrawPrimitive */
         pts = g_cn_multi_pts;
         ST_TRY("ps", dev->lpVtbl->SetPixelShader(dev, NULL));
         ST_TRY("vs", dev->lpVtbl->SetVertexShader(dev, vs_two));
         ST_TRY("decl", dev->lpVtbl->SetVertexDeclaration(dev, decl_color));
         ST_TRY("stream0", dev->lpVtbl->SetStreamSource(dev, 0, vb_pos, 0, 3 * sizeof(float)));
         ST_TRY("stream1", dev->lpVtbl->SetStreamSource(dev, 1, vb_color, 0, 4 * sizeof(float)));
         ST_TRY("draw", dev->lpVtbl->DrawPrimitive(dev, D3DPT_TRIANGLELIST, 0, 1));
         dev->lpVtbl->SetStreamSource(dev, 1, NULL, 0, 0);
      } else {
         /* 索引的用户内存顶点：位置与颜色都在 stream 0 的用户内存里，步距 28 字节；走绘制 2 号入口。
            D3D9 的 UP 系列只支持单流（SDK 文档明说），所以这里不绑第二流。 */
         static const WORD idx[3] = { 0, 1, 2 };
         float vp[3][7];
         int v;
         pts = g_cn_upidx_pts;
         for (v = 0; v < 3; v++) {
            vp[v][0] = g_ff_pos[v][0];
            vp[v][1] = g_ff_pos[v][1];
            vp[v][2] = g_ff_pos[v][2];
            vp[v][3] = 1.0f; /* 三个顶点同黄 */
            vp[v][4] = 1.0f;
            vp[v][5] = 0.0f;
            vp[v][6] = 1.0f;
         }
         ST_TRY("ps", dev->lpVtbl->SetPixelShader(dev, NULL));
         ST_TRY("vs", dev->lpVtbl->SetVertexShader(dev, vs_two));
         ST_TRY("decl", dev->lpVtbl->SetVertexDeclaration(dev, decl_poscolor));
         ST_TRY("draw", dev->lpVtbl->DrawIndexedPrimitiveUP(dev, D3DPT_TRIANGLELIST, 0, 3, 1, idx, D3DFMT_INDEX16,
                                                           vp, 7 * sizeof(float)));
      }
      ST_TRY("end", dev->lpVtbl->EndScene(dev));
      ST_TRY("present", dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL));
      printf("  const[%d]: draw/end/present %s hr=0x%08lx\n", i, SUCCEEDED(hr) ? "ok" : step, (unsigned long)hr);
      test_hr(SUCCEEDED(hr), draw_nm, hr);

      /* 防闪烁：每幅画面保持约 1.1 秒（至少 1 秒），期间没有别的变化；Linkr 截图在这 1.1 秒里做 */
      g_step = "cn_hold";
      pump_for_ms(TRI_HOLD_MS);

      g_step = "cn_read";
      {
         unsigned long got[2] = { 0, 0 };
         HRESULT last = E_FAIL;
         int got_all = st_read_points(dev, pts, 2, got, &last);
         int match = got_all && got[0] == pts[0].want && got[1] == pts[1].want;
         printf("  cn_read[%d]: (%d,%d) got=0x%08lx want=0x%08lx (%d,%d) got=0x%08lx want=0x%08lx match=%s\n", i,
                pts[0].x, pts[0].y, got[0], pts[0].want, pts[1].x, pts[1].y, got[1], pts[1].want,
                match ? "yes" : "no");
         if (!match && !got_all)
            printf("  cn_read[%d]: API failure hr=0x%08lx\n", i, (unsigned long)last);
         test_result(match, read_nm);
      }
   }

cleanup:
   /* 先隐藏再释放设备，窗口不会在销毁瞬间闪回别的颜色（-clear 同款顺序） */
   if (w)
      ShowWindow(w, SW_HIDE);
   if (ib)
      ib->lpVtbl->Release(ib);
   if (vb_color)
      vb_color->lpVtbl->Release(vb_color);
   if (vb_inst)
      vb_inst->lpVtbl->Release(vb_inst);
   if (vb_pos)
      vb_pos->lpVtbl->Release(vb_pos);
   if (decl_poscolor)
      decl_poscolor->lpVtbl->Release(decl_poscolor);
   if (decl_color)
      decl_color->lpVtbl->Release(decl_color);
   if (decl_inst)
      decl_inst->lpVtbl->Release(decl_inst);
   if (decl_pos)
      decl_pos->lpVtbl->Release(decl_pos);
   if (ps_branch)
      ps_branch->lpVtbl->Release(ps_branch);
   if (vs_two)
      vs_two->lpVtbl->Release(vs_two);
   if (vs_color)
      vs_color->lpVtbl->Release(vs_color);
   if (vs_inst)
      vs_inst->lpVtbl->Release(vs_inst);
   if (vs_loop)
      vs_loop->lpVtbl->Release(vs_loop);
   if (dev)
      dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -tex：DXT1/3/5 采样、渲染到纹理再采样、立方体与体纹理采样、StretchRect ----
 * 固定功能采样（不给着色器），七相各一幅静止画面，每幅 Present 后保持约 1.1 秒并读回内外两点。
 * 三角形与读回点同 -tri/-ff（顶点像素 (72,180)、(184,180)、(128,76)，内点 (128,145)、外点 (24,40)），
 * 顶点 UV (0,0)/(1,0)/(0,1)，内点的纹理坐标是重心权 (0.332,0.337)，外点是 (-0.174,1.346)。
 * 每相只换被测的纹理对象与采样路径，其余状态每相显式设全（寻址 WRAP、最近过滤、阶段 0 运算），
 * 光照一律关（FVF 无法线时几何全黑，-ff/-states 同款），互不叠加：
 *   dxt1    D3DFMT_DXT1 的 4x4 纹理（恰好一块 8 字节），颜色 0 项填红 565 0xF800、颜色 1 项 0、
 *           2 位索引全 0（全部纹素取颜色 0）；5/6 位分量按位扩展是精确 255/255/0。内点读回红。
 *   dxt3    D3DFMT_DXT3 与前一项相同填绿 0x07E0：块首 8 字节是 16 个纹素各 4 位 Alpha，全 0xF（4 位扩展精确
 *           255），后跟 8 字节颜色块。内点读回绿。
 *   dxt5    D3DFMT_DXT5 与前一项相同填蓝 0x001F：块首 a0=255、a1=0、3 位索引全 0（索引 0 = a0 = 255），
 *           后跟颜色块。内点读回蓝。
 *   rtt     渲染到纹理：256x256 的 RENDERTARGET 纹理 Clear 全蓝、Clear 绿矩形 (96,96)-(192,192)，
 *           并把标准三角形画进这张纹理；换回后备缓冲后把它当纹理采样、画盖满视口的大三角形
 *           （UV = 像素/256）。内点 UV (0.502,0.568) 落在绿矩形内读回绿；外点 UV (0.096,0.158)
 *           落在蓝底读回蓝——与后备缓冲的深灰底不同色，采样真的取到了这张纹理。
 *   cube    六面同红的 4x4 立方体纹理。FVF 纹理坐标取 3 个分量（D3DFVF_TEXCOORDSIZE3），三顶点同为
 *           (0,0,1)：方向 +z 选 +Z 面，面内坐标 (x/z,-y/z)=(0,0)，内点读回红。
 *   vol     4x4x4 各体素同品红的体纹理，纹理坐标 3 分量同 (0.5,0.5,0.5)（体中部，任意切片同色），
 *           内点读回品红。
 *   stretch StretchRect：4x4 单色黄纹理（DEFAULT 池）的 0 级表面拉伸到后备缓冲的矩形
 *           (64,96)-(192,224)。内点 (128,145) 在矩形内读回黄，外点 (24,40) 在矩形外读回深灰底。
 *           源纹理按后备缓冲格式建（X8R8G8B8/A8R8G8B8 同为 32 位且逐字节填色），不涉及格式转换。
 */

/* 七相的读回期望值（24 位拼包 0x00RRGGBB；外点除 rtt 外一律深灰底） */
static const struct {
   const char *name;    /* 相名：打进日志行 */
   unsigned long in_want, out_want;
} g_tx_phases[7] = {
   { "dxt1", 0x00FF0000ul, TRI_BG },     /* DXT1 红 */
   { "dxt3", 0x0000FF00ul, TRI_BG },     /* DXT3 绿 */
   { "dxt5", 0x000000FFul, TRI_BG },     /* DXT5 蓝 */
   { "rtt", 0x0000FF00ul, 0x000000FFul }, /* 内点读绿矩形，外点读纹理蓝底 */
   { "cube", 0x00FF0000ul, TRI_BG },     /* +Z 面红 */
   { "vol", 0x00FF00FFul, TRI_BG },      /* 体素品红 */
   { "stretch", 0x00FFFF00ul, TRI_BG },  /* 拉伸矩形黄 */
};

/* DXT1 颜色块的 2 位索引全 0：全部纹素取颜色 0 项；颜色 1 项写 0（0 < c0 保持四色模式）。 */
static void
tex_fill_dxt1(unsigned char *bits, int pitch, void *ctx)
{
   unsigned c0 = (unsigned)(uintptr_t)ctx;
   (void)pitch; /* 4x4 每级行距就是一块 8 字节 */
   bits[0] = (unsigned char)(c0 & 0xFF);
   bits[1] = (unsigned char)(c0 >> 8);
   bits[2] = 0;
   bits[3] = 0;
   memset(bits + 4, 0, 4); /* 16 纹素 x 2 位索引 */
}

/* DXT3 块：8 字节 Alpha（16 纹素 x 4 位，全 0xF = 255）+ 8 字节颜色块 */
static void
tex_fill_dxt3(unsigned char *bits, int pitch, void *ctx)
{
   unsigned c0 = (unsigned)(uintptr_t)ctx;
   (void)pitch;
   memset(bits, 0xFF, 8);
   bits[8] = (unsigned char)(c0 & 0xFF);
   bits[9] = (unsigned char)(c0 >> 8);
   bits[10] = 0;
   bits[11] = 0;
   memset(bits + 12, 0, 4);
}

/* DXT5 块：a0=255、a1=0、6 字节 3 位索引全 0（索引 0 = a0）+ 8 字节颜色块 */
static void
tex_fill_dxt5(unsigned char *bits, int pitch, void *ctx)
{
   unsigned c0 = (unsigned)(uintptr_t)ctx;
   (void)pitch;
   bits[0] = 0xFF;
   bits[1] = 0x00;
   memset(bits + 2, 0, 6);
   bits[8] = (unsigned char)(c0 & 0xFF);
   bits[9] = (unsigned char)(c0 >> 8);
   bits[10] = 0;
   bits[11] = 0;
   memset(bits + 12, 0, 4);
}

/* A8R8G8B8 类 32 位单色整级填色（ctx 是 struct tex_rgba） */
struct tex_rgba {
   unsigned r, g, b, a;
   unsigned w, h;
};
static void
tex_fill_rgba(unsigned char *bits, int pitch, void *ctx)
{
   const struct tex_rgba *c = (const struct tex_rgba *)ctx;
   int x, y;
   /* 小端内存字节序是 B,G,R,A；行距按 Pitch */
   for (y = 0; y < (int)c->h; y++) {
      unsigned char *row = bits + (size_t)y * (size_t)pitch;
      for (x = 0; x < (int)c->w; x++) {
         row[x * 4 + 0] = (unsigned char)c->b;
         row[x * 4 + 1] = (unsigned char)c->g;
         row[x * 4 + 2] = (unsigned char)c->r;
         row[x * 4 + 3] = (unsigned char)c->a;
      }
   }
}

/* 2D 纹理 SYSTEMMEM→DEFAULT 上传：建 SYSTEMMEM、锁 0 级、按回调填整级、解锁，再建 DEFAULT 并
   UpdateTexture 拷入。每步返回码打在一行里。不走 MANAGED——D3D9On12 建 MANAGED 纹理失败（-ff 同款）。
   返回 1 = 建成并填好。 */
static int
tex_upload_2d(IDirect3DDevice9Ex *dev, unsigned w, unsigned h, D3DFORMAT fmt, const char *tag,
              void (*fill)(unsigned char *, int, void *), void *ctx, IDirect3DTexture9 **out)
{
   IDirect3DTexture9 *sys = NULL;
   D3DLOCKED_RECT lr;
   HRESULT h1, h2, h3, h4, h5;
   *out = NULL;
   h1 = dev->lpVtbl->CreateTexture(dev, w, h, 1, 0, fmt, D3DPOOL_SYSTEMMEM, &sys, NULL);
   h2 = SUCCEEDED(h1) ? sys->lpVtbl->LockRect(sys, 0, &lr, NULL, 0) : h1;
   h3 = h2;
   if (SUCCEEDED(h2)) {
      fill((unsigned char *)lr.pBits, lr.Pitch, ctx);
      h3 = sys->lpVtbl->UnlockRect(sys, 0);
   }
   h4 = SUCCEEDED(h3) ? dev->lpVtbl->CreateTexture(dev, w, h, 1, 0, fmt, D3DPOOL_DEFAULT, out, NULL) : h3;
   h5 = SUCCEEDED(h4) ? dev->lpVtbl->UpdateTexture(dev, (IDirect3DBaseTexture9 *)sys,
                                                   (IDirect3DBaseTexture9 *)(*out))
                      : h4;
   printf("  tx: texture %s %ux%u fmt=0x%08lx SysMem create/lock/unlock + Default create/update = "
          "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
          tag, w, h, (unsigned long)fmt, (unsigned long)h1, (unsigned long)h2, (unsigned long)h3,
          (unsigned long)h4, (unsigned long)h5);
   if (sys)
      sys->lpVtbl->Release(sys);
   if (FAILED(h5) && *out) {
      (*out)->lpVtbl->Release(*out);
      *out = NULL;
   }
   return SUCCEEDED(h5) && *out != NULL;
}

/* ---- -tex 的可见窗口：与 -states 同款深灰底，标题与类名区分开 ---------------------------------- */
static HWND
make_tex_window(void)
{
   WNDCLASSA wc;
   RECT r;
   HWND w;
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = clear_wndproc;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.hbrBackground = CreateSolidBrush(RGB(64, 64, 64)); /* 出现即是深灰，与每幅画面的 Clear 底色一致 */
   wc.lpszClassName = "gpu-win d3d9probe tex window";
   RegisterClassA(&wc); /* 重复注册失败没有关系：同名类已存在，CreateWindowExA 仍用它 */
   /* 客户区固定 256x256（Linkr 截图的对象），按它算外框尺寸 */
   r.left = r.top = 0;
   r.right = 256;
   r.bottom = 256;
   AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
   w = CreateWindowExA(0, wc.lpszClassName, "d3d9probe -tex", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                       CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
   if (w) {
      ShowWindow(w, SW_SHOW);
      UpdateWindow(w);
   }
   return w;
}

/* ---- -tex：七相纹理采样与读回 ------------------------------------------------------------------ */
static void
run_tex(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DTexture9 *dxt[3] = { NULL, NULL, NULL };
   IDirect3DTexture9 *rtex = NULL;
   IDirect3DSurface9 *rtex_surf = NULL;
   IDirect3DCubeTexture9 *cube = NULL;
   IDirect3DVolumeTexture9 *vol = NULL;
   IDirect3DTexture9 *strc = NULL;
   IDirect3DSurface9 *strc_surf = NULL;
   IDirect3DSurface9 *bb = NULL; /* 后备缓冲：rtt 相的返回目标与 stretch 相的目的地 */
   D3DSURFACE_DESC bbd;
   D3DCAPS9 caps;
   D3DMATRIX ident;
   DWORD white = 0xFFFFFFFFul;
   HRESULT hr = E_FAIL;
   int i, dxt_ok, rtex_ok, cv_ok, strc_ok, state_ok;
   char draw_nm[16], read_nm[16];

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("tx_window");
      test_skip("tx_texobj");
      test_skip("tx_rtexobj");
      test_skip("tx_cvtexobj");
      test_skip("tx_strobj");
      test_skip("tx_state");
      test_skip("tx_draw1");
      test_skip("tx_read1");
      test_skip("tx_draw2");
      test_skip("tx_read2");
      test_skip("tx_draw3");
      test_skip("tx_read3");
      test_skip("tx_draw4");
      test_skip("tx_read4");
      test_skip("tx_draw5");
      test_skip("tx_read5");
      test_skip("tx_draw6");
      test_skip("tx_read6");
      test_skip("tx_draw7");
      test_skip("tx_read7");
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  tex: %u adapters, running on adapter %u only\n", n, g_adapter);

   g_step = "tx_window";
   w = make_tex_window();
   if (!w) {
      printf("ERROR: CreateWindowExA for the visible window failed gle=%lu\n", (unsigned long)GetLastError());
   } else {
      D3DPRESENT_PARAMETERS pp;
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      /* COPY：Present 之后后备缓冲内容保留，GetRenderTargetData 读回才有定义（DISCARD 不保证） */
      pp.SwapEffect = D3DSWAPEFFECT_COPY;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_UNKNOWN; /* 窗口模式跟桌面格式 */
      pp.hDeviceWindow = w;
      hr = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev);
      printf("  adapter[%u]: CreateDeviceEx(HAL, copy, visible) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr, (void *)dev);
   }
   test_hr(SUCCEEDED(hr) && dev, "tx_window", hr);
   if (!dev) {
      if (w) {
         ShowWindow(w, SW_HIDE);
         DestroyWindow(w);
      }
      test_skip("tx_texobj");
      test_skip("tx_rtexobj");
      test_skip("tx_cvtexobj");
      test_skip("tx_strobj");
      test_skip("tx_state");
      test_skip("tx_draw1");
      test_skip("tx_read1");
      test_skip("tx_draw2");
      test_skip("tx_read2");
      test_skip("tx_draw3");
      test_skip("tx_read3");
      test_skip("tx_draw4");
      test_skip("tx_read4");
      test_skip("tx_draw5");
      test_skip("tx_read5");
      test_skip("tx_draw6");
      test_skip("tx_read6");
      test_skip("tx_draw7");
      test_skip("tx_read7");
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }
   /* 能力记录行（不是判据，板上判读用）：立方体与体纹理能力位，加 DXT 与立方体/体纹理的格式查询。
      板上若 cube/vol 相失败，先看这几项是不是 0/不支持，再判是资源路径还是采样路径的问题。 */
   memset(&caps, 0, sizeof(caps));
   hr = d9->lpVtbl->GetDeviceCaps(d9, g_adapter, D3DDEVTYPE_HAL, &caps);
   {
      HRESULT hd1 = SUCCEEDED(hr) ? d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                                  0, D3DRTYPE_TEXTURE, D3DFMT_DXT1)
                                  : hr;
      HRESULT hd3 = SUCCEEDED(hr) ? d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                                  0, D3DRTYPE_TEXTURE, D3DFMT_DXT3)
                                  : hr;
      HRESULT hd5 = SUCCEEDED(hr) ? d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                                  0, D3DRTYPE_TEXTURE, D3DFMT_DXT5)
                                  : hr;
      HRESULT hc = SUCCEEDED(hr) ? d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                                 0, D3DRTYPE_CUBETEXTURE, D3DFMT_A8R8G8B8)
                                 : hr;
      HRESULT hv = SUCCEEDED(hr) ? d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                                 0, D3DRTYPE_VOLUMETEXTURE, D3DFMT_A8R8G8B8)
                                 : hr;
      printf("  tx: GetDeviceCaps(HAL) hr=0x%08lx texcaps cubemap=%d volume=%d mipvolumemap=%d\n",
             (unsigned long)hr, (int)(caps.TextureCaps & D3DPTEXTURECAPS_CUBEMAP ? 1 : 0),
             (int)(caps.TextureCaps & D3DPTEXTURECAPS_VOLUMEMAP ? 1 : 0),
             (int)(caps.TextureCaps & D3DPTEXTURECAPS_MIPVOLUMEMAP ? 1 : 0));
      printf("  tx: CheckDeviceFormat hr= dxt1=0x%08lx dxt3=0x%08lx dxt5=0x%08lx cube(A8R8G8B8)=0x%08lx "
             "volume(A8R8G8B8)=0x%08lx (record only)\n",
             (unsigned long)hd1, (unsigned long)hd3, (unsigned long)hd5, (unsigned long)hc, (unsigned long)hv);
   }

   /* 三张 4x4 DXT 压缩纹理：4x4 恰好一个压缩块，红/绿/蓝的 565 分量按位扩展都是精确 255/0 */
   g_step = "tx_texobj";
   {
      struct { void (*fill)(unsigned char *, int, void *); unsigned rgb565; const char *tag; } dxt_spec[3] = {
         { tex_fill_dxt1, 0xF800ul, "dxt1-red" },  /* 红 (255,0,0) */
         { tex_fill_dxt3, 0x07E0ul, "dxt3-green" }, /* 绿 (0,255,0) */
         { tex_fill_dxt5, 0x001Ful, "dxt5-blue" }, /* 蓝 (0,0,255) */
      };
      dxt_ok = 1;
      for (i = 0; i < 3; i++) {
         void *ctx = (void *)(uintptr_t)dxt_spec[i].rgb565;
         if (!tex_upload_2d(dev, 4, 4, (D3DFORMAT)(i == 0 ? D3DFMT_DXT1 : (i == 1 ? D3DFMT_DXT3 : D3DFMT_DXT5)),
                            dxt_spec[i].tag, dxt_spec[i].fill, ctx, &dxt[i]))
            dxt_ok = 0;
      }
   }
   test_result(dxt_ok, "tx_texobj");

   /* 渲染到纹理的目标：RENDERTARGET 用途的 2D 纹理加它的 0 级表面 */
   g_step = "tx_rtexobj";
   {
      HRESULT h1 = dev->lpVtbl->CreateTexture(dev, 256, 256, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                              D3DPOOL_DEFAULT, &rtex, NULL);
      HRESULT h2 = SUCCEEDED(h1) ? rtex->lpVtbl->GetSurfaceLevel(rtex, 0, &rtex_surf) : h1;
      printf("  tx: rendertarget texture 256x256 A8R8G8B8 create/getsurface = 0x%08lx 0x%08lx\n",
             (unsigned long)h1, (unsigned long)h2);
      rtex_ok = SUCCEEDED(h2) && rtex != NULL && rtex_surf != NULL;
   }
   test_result(rtex_ok, "tx_rtexobj");

   /* 立方体纹理（六面同红）与体纹理（4x4x4 各体素同品红）：SYSTEMMEM 建纹填色，UpdateTexture 拷进 DEFAULT */
   g_step = "tx_cvtexobj";
   {
      IDirect3DCubeTexture9 *csys = NULL;
      IDirect3DVolumeTexture9 *vsys = NULL;
      struct tex_rgba red = { 255, 0, 0, 255, 4, 4 };
      struct tex_rgba magenta = { 255, 0, 255, 255, 4, 4 };
      HRESULT h1, h2, h3, h4, h5;
      int f;
      h1 = dev->lpVtbl->CreateCubeTexture(dev, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &csys, NULL);
      h2 = h1;
      if (SUCCEEDED(h1)) {
         /* 逐面锁、逐面填同一种红；任何一面失败都记进 h2 */
         for (f = 0; f < 6 && SUCCEEDED(h2); f++) {
            D3DLOCKED_RECT lr;
            h2 = csys->lpVtbl->LockRect(csys, (D3DCUBEMAP_FACES)f, 0, &lr, NULL, 0);
            if (SUCCEEDED(h2)) {
               tex_fill_rgba((unsigned char *)lr.pBits, lr.Pitch, &red);
               h2 = csys->lpVtbl->UnlockRect(csys, (D3DCUBEMAP_FACES)f, 0);
            }
         }
      }
      h3 = SUCCEEDED(h2) ? dev->lpVtbl->CreateCubeTexture(dev, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                                          &cube, NULL)
                         : h2;
      h4 = SUCCEEDED(h3) ? dev->lpVtbl->UpdateTexture(dev, (IDirect3DBaseTexture9 *)csys,
                                                      (IDirect3DBaseTexture9 *)cube)
                         : h3;
      h5 = SUCCEEDED(h4) ? dev->lpVtbl->CreateVolumeTexture(dev, 4, 4, 4, 1, 0, D3DFMT_A8R8G8B8,
                                                            D3DPOOL_SYSTEMMEM, &vsys, NULL)
                         : h4;
      if (SUCCEEDED(h5)) {
         D3DLOCKED_BOX lb;
         HRESULT hl = vsys->lpVtbl->LockBox(vsys, 0, &lb, NULL, 0);
         if (SUCCEEDED(hl)) {
            int z, y, x;
            for (z = 0; z < 4; z++) {
               for (y = 0; y < 4; y++) {
                  unsigned char *row = (unsigned char *)lb.pBits + (size_t)z * (size_t)lb.SlicePitch +
                                       (size_t)y * (size_t)lb.RowPitch;
                  for (x = 0; x < 4; x++) {
                     /* A8R8G8B8 小端内存字节序是 B,G,R,A */
                     row[x * 4 + 0] = (unsigned char)magenta.b;
                     row[x * 4 + 1] = (unsigned char)magenta.g;
                     row[x * 4 + 2] = (unsigned char)magenta.r;
                     row[x * 4 + 3] = (unsigned char)magenta.a;
                  }
               }
            }
            hl = vsys->lpVtbl->UnlockBox(vsys, 0);
         }
         h5 = hl;
      }
      if (SUCCEEDED(h5)) {
         h5 = dev->lpVtbl->CreateVolumeTexture(dev, 4, 4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &vol, NULL);
         if (SUCCEEDED(h5))
            h5 = dev->lpVtbl->UpdateTexture(dev, (IDirect3DBaseTexture9 *)vsys, (IDirect3DBaseTexture9 *)vol);
      }
      printf("  tx: cube 4x4 faces fill + Default create/update = 0x%08lx 0x%08lx 0x%08lx 0x%08lx; "
             "volume 4x4x4 fill + Default create/update = 0x%08lx 0x%08lx\n",
             (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4, (unsigned long)h5, h5);
      cv_ok = SUCCEEDED(h5) && cube != NULL && vol != NULL;
      if (csys)
         csys->lpVtbl->Release(csys);
      if (vsys)
         vsys->lpVtbl->Release(vsys);
   }
   test_result(cv_ok, "tx_cvtexobj");

   /* StretchRect 的源：4x4 单色黄纹理（按后备缓冲格式建，避免格式转换），加它的 0 级表面 */
   g_step = "tx_strobj";
   {
      /* 后备缓冲先取到：bb 是 rtt 相的返回目标与 stretch 相的目的地，bbd.Format 决定源纹理格式 */
      memset(&bbd, 0, sizeof(bbd));
      HRESULT h0 = dev->lpVtbl->GetRenderTarget(dev, 0, &bb);
      HRESULT h1 = SUCCEEDED(h0) ? bb->lpVtbl->GetDesc(bb, &bbd) : h0;
      struct tex_rgba yellow = { 255, 255, 0, 255, 4, 4 };
      HRESULT h2 = SUCCEEDED(h1)
                      ? tex_upload_2d(dev, 4, 4, bbd.Format, "stretch-yellow", tex_fill_rgba, &yellow, &strc)
                         ? S_OK
                         : E_FAIL
                      : h1;
      HRESULT h3 = SUCCEEDED(h2) ? strc->lpVtbl->GetSurfaceLevel(strc, 0, &strc_surf) : h2;
      printf("  tx: stretch src getrt/getdesc/upload/getsurface = 0x%08lx 0x%08lx 0x%08lx 0x%08lx fmt=0x%08lx\n",
             (unsigned long)h0, (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)bbd.Format);
      strc_ok = SUCCEEDED(h3) && strc != NULL && strc_surf != NULL;
   }
   test_result(strc_ok, "tx_strobj");

   /* 各相公共状态：剔除关、光照关、单位矩阵、阶段 0 寻址 WRAP 与最近过滤（每相都依赖，先设好并判一次） */
   memset(&ident, 0, sizeof(ident));
   ident._11 = ident._22 = ident._33 = ident._44 = 1.0f;
   g_step = "tx_state";
   {
      HRESULT s1 = dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
      HRESULT s2 = SUCCEEDED(s1) ? dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, FALSE) : s1;
      HRESULT s3 = SUCCEEDED(s2) ? dev->lpVtbl->SetTransform(dev, D3DTS_WORLD, &ident) : s2;
      HRESULT s4 = SUCCEEDED(s3) ? dev->lpVtbl->SetTransform(dev, D3DTS_VIEW, &ident) : s3;
      HRESULT s5 = SUCCEEDED(s4) ? dev->lpVtbl->SetTransform(dev, D3DTS_PROJECTION, &ident) : s4;
      HRESULT s6 = SUCCEEDED(s5) ? dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_WRAP) : s5;
      HRESULT s7 = SUCCEEDED(s6) ? dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_WRAP) : s6;
      HRESULT s8 = SUCCEEDED(s7) ? dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT) : s7;
      HRESULT s9 = SUCCEEDED(s8) ? dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT) : s8;
      printf("  tx: Cull/Light/World/View/Proj/AddrU/AddrV/MinF/MagF = "
             "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
             (unsigned long)s1, (unsigned long)s2, (unsigned long)s3, (unsigned long)s4, (unsigned long)s5,
             (unsigned long)s6, (unsigned long)s7, (unsigned long)s8, (unsigned long)s9);
      state_ok = SUCCEEDED(s9);
   }
   test_result(state_ok, "tx_state");
   if (!state_ok) {
      test_skip("tx_draw1");
      test_skip("tx_read1");
      test_skip("tx_draw2");
      test_skip("tx_read2");
      test_skip("tx_draw3");
      test_skip("tx_read3");
      test_skip("tx_draw4");
      test_skip("tx_read4");
      test_skip("tx_draw5");
      test_skip("tx_read5");
      test_skip("tx_draw6");
      test_skip("tx_read6");
      test_skip("tx_draw7");
      test_skip("tx_read7");
      goto cleanup;
   }

   for (i = 0; i < 7; i++) {
      /* 相 0..3 用 2 分量 UV（步距 6 float，扁平数组保证 3 个顶点连续），cube/vol 用 3 分量 UV
         （步距 7 float）。DrawPrimitiveUP 按步距连续取顶点，行宽与步距不一致会读到错位数据。 */
      float tri6[18];  /* x,y,z,diffuse,u,v × 3：步距 6 的相 */
      float verts[3][7]; /* x,y,z,diffuse,u,v,w × 3：步距 7 的相（行宽 = 步距） */
      const void *vptr;
      int stride;
      int v;
      int need_dxt = (i <= 2), need_rtex = (i == 3), need_cv = (i == 4 || i == 5), need_strc = (i == 6);
      snprintf(draw_nm, sizeof(draw_nm), "tx_draw%d", i + 1);
      snprintf(read_nm, sizeof(read_nm), "tx_read%d", i + 1);
      if ((need_dxt && !dxt_ok) || (need_rtex && !rtex_ok) || (need_cv && !cv_ok) || (need_strc && !strc_ok)) {
         /* 依赖的纹理没建成，本相无从谈起：打 SKIP */
         test_skip(draw_nm);
         test_skip(read_nm);
         continue;
      }
      if (i <= 3) {
         /* 公共顶点：位置同 -tri/-ff；漫反射白（MODULATE 下纹理色直通）；UV (0,0)/(1,0)/(0,1) */
         for (v = 0; v < 3; v++) {
            tri6[v * 6 + 0] = g_ff_pos[v][0];
            tri6[v * 6 + 1] = g_ff_pos[v][1];
            tri6[v * 6 + 2] = g_ff_pos[v][2];
            memcpy(&tri6[v * 6 + 3], &white, sizeof(DWORD));
            tri6[v * 6 + 4] = g_ff_uv[v][0];
            tri6[v * 6 + 5] = g_ff_uv[v][1];
         }
         vptr = tri6;
         stride = 6;
      } else if (i == 4 || i == 5) {
         for (v = 0; v < 3; v++) {
            verts[v][0] = g_ff_pos[v][0];
            verts[v][1] = g_ff_pos[v][1];
            verts[v][2] = g_ff_pos[v][2];
            memcpy(&verts[v][3], &white, sizeof(DWORD));
            verts[v][6] = 0.0f;
         }
         if (i == 4) {
            for (v = 0; v < 3; v++) { /* 立方体：方向 (0,0,1) -> +Z 面、面内 (0,0) */
               verts[v][4] = 0.0f;
               verts[v][5] = 0.0f;
               verts[v][6] = 1.0f;
            }
         } else {
            for (v = 0; v < 3; v++) { /* 体纹理：体中部，任意切片同色 */
               verts[v][4] = 0.5f;
               verts[v][5] = 0.5f;
               verts[v][6] = 0.5f;
            }
         }
         vptr = verts;
         stride = 7;
      } else {
         vptr = tri6; /* stretch 相不画，占位 */
         stride = 6;
      }

      g_step = "tx_draw";
      {
         HRESULT h1 = dev->lpVtbl->BeginScene(dev);
         HRESULT h2 = SUCCEEDED(h1) ? dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0)
                                    : h1;
         /* 阶段 0 每相显式设全：采样相 MODULATE(TEXTURE, DIFFUSE)，stretch 相用不到纹理直通顶点色 */
         HRESULT h3 = SUCCEEDED(h2) ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP,
                                                                        i == 6 ? D3DTOP_SELECTARG1
                                                                               : D3DTOP_MODULATE)
                                    : h2;
         HRESULT h4 = SUCCEEDED(h3) ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1,
                                                                        i == 6 ? D3DTA_DIFFUSE : D3DTA_TEXTURE)
                                    : h3;
         HRESULT h5 = SUCCEEDED(h4)
                         ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG2, D3DTA_DIFFUSE)
                         : h4;
         HRESULT h6 = SUCCEEDED(h5)
                         ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1)
                         : h5;
         HRESULT h7 = SUCCEEDED(h6)
                         ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE)
                         : h6;
         HRESULT ht = h7;
         HRESULT hd = h7;
         if (i == 3) {
            /* rtt 相：先在纹理上画（全蓝 Clear + 绿矩形 Clear + 标准三角形），再换回后备缓冲采样它。
               t5..t12 是这一相特有的十二步，返回码单打一行。 */
            HRESULT t1 = SUCCEEDED(h7) ? dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1) : h7;
            /* 画进纹理的阶段：直通顶点色（绿），不绑纹理 */
            HRESULT t2 = SUCCEEDED(t1) ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP,
                                                                           D3DTOP_SELECTARG1)
                                       : t1;
            HRESULT t3 = SUCCEEDED(t2) ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1,
                                                                           D3DTA_DIFFUSE)
                                       : t2;
            HRESULT t4 = SUCCEEDED(t3) ? dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)NULL) : t3;
            HRESULT t5 = SUCCEEDED(t4) ? dev->lpVtbl->SetRenderTarget(dev, 0, rtex_surf) : t4;
            HRESULT t6 = SUCCEEDED(t5) ? dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET,
                                                            0x000000FFul | 0xFF000000ul, 1.0f, 0)
                                       : t5;
            RECT grn = { 96, 96, 192, 192 };
            D3DRECT *grn_r = (D3DRECT *)&grn; /* Clear 的形参是 const D3DRECT*，与 RECT 同布局 */
            HRESULT t7 = SUCCEEDED(t6) ? dev->lpVtbl->Clear(dev, 1, grn_r, D3DCLEAR_TARGET,
                                                            0x0000FF00ul | 0xFF000000ul, 1.0f, 0)
                                       : t6;
            /* 标准三角形画进纹理（绿），证明绘制也落在纹理上，不只是 Clear */
            HRESULT t8 = t7;
            {
               float rverts[3][6];
               int rv;
               for (rv = 0; rv < 3; rv++) {
                  rverts[rv][0] = g_ff_pos[rv][0];
                  rverts[rv][1] = g_ff_pos[rv][1];
                  rverts[rv][2] = g_ff_pos[rv][2];
                  memcpy(&rverts[rv][3], &g_ff_phases[0].color, sizeof(DWORD)); /* 顶点色绿 0x0000FF00 */
                  rverts[rv][4] = g_ff_uv[rv][0];
                  rverts[rv][5] = g_ff_uv[rv][1];
               }
               t8 = SUCCEEDED(t7) ? dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, rverts,
                                                                 6 * sizeof(float))
                                  : t7;
            }
            HRESULT t9 = SUCCEEDED(t8) ? dev->lpVtbl->SetRenderTarget(dev, 0, bb) : t8;
            /* 换回后备缓冲：阶段改回 MODULATE(TEXTURE, DIFFUSE)，绑上刚画好的纹理 */
            HRESULT t10 = SUCCEEDED(t9) ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP,
                                                                            D3DTOP_MODULATE)
                                        : t9;
            HRESULT t11 = SUCCEEDED(t10) ? dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1,
                                                                             D3DTA_TEXTURE)
                                         : t10;
            HRESULT t12 = SUCCEEDED(t11) ? dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)rtex) : t11;
            printf("  tx: rtt Fvf/Op/Arg/Tex/SetRT/ClearB/ClearRect/DrawTri/SetRTBack/Op/Arg/Tex = "
                   "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
                   (unsigned long)t1, (unsigned long)t2, (unsigned long)t3, (unsigned long)t4, (unsigned long)t5,
                   (unsigned long)t6, (unsigned long)t7, (unsigned long)t8, (unsigned long)t9,
                   (unsigned long)t10, (unsigned long)t11, (unsigned long)t12);
            ht = t12;
            /* 采样三角形换成盖满视口的大三角形（UV = 像素/256）：内点 UV (0.502,0.568) 落在绿矩形
               [0.375,0.75)² 读回绿；外点 UV (0.096,0.158) 落在蓝底读回蓝。标准三角形盖不住外点
               (24,40)，读回只会是深灰底，分不出纹理内容。 */
            {
               static const float big[3][2] = { { -1.0f, -1.0f }, { 3.0f, -1.0f }, { -1.0f, 3.0f } };
               static const float buv[3][2] = { { 0.0f, 1.0f }, { 2.0f, 1.0f }, { 0.0f, -1.0f } };
               for (v = 0; v < 3; v++) {
                  tri6[v * 6 + 0] = big[v][0];
                  tri6[v * 6 + 1] = big[v][1];
                  tri6[v * 6 + 2] = 0.5f;
                  memcpy(&tri6[v * 6 + 3], &white, sizeof(DWORD));
                  tri6[v * 6 + 4] = buv[v][0];
                  tri6[v * 6 + 5] = buv[v][1];
               }
            }
         } else if (i == 4 || i == 5) {
            /* cube/vol 相：3 分量 UV 的 FVF 加对应纹理 */
            HRESULT t1 = SUCCEEDED(h7) ? dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1
                                                                     | D3DFVF_TEXCOORDSIZE3(0))
                                       : h7;
            HRESULT t2 = SUCCEEDED(t1)
                             ? dev->lpVtbl->SetTexture(dev, 0, i == 4 ? (IDirect3DBaseTexture9 *)cube
                                                                      : (IDirect3DBaseTexture9 *)vol)
                             : t1;
            ht = t2;
         } else if (i <= 2) {
            /* DXT 三相：2 分量 UV 的 FVF 加对应纹理 */
            HRESULT t1 = SUCCEEDED(h7) ? dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1) : h7;
            HRESULT t2 = SUCCEEDED(t1) ? dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)dxt[i]) : t1;
            ht = t2;
         } else {
            /* stretch 相：不绑纹理 */
            HRESULT t1 = SUCCEEDED(h7) ? dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)NULL) : h7;
            ht = t1;
         }
         if (i == 6) {
            /* StretchRect：4x4 黄纹理拉伸到后备缓冲的 (64,96)-(192,224)，内点在内、外点在外 */
            RECT dst = { 64, 96, 192, 224 };
            hd = SUCCEEDED(ht) ? dev->lpVtbl->StretchRect(dev, strc_surf, NULL, bb, &dst, D3DTEXF_POINT) : ht;
         } else {
            hd = SUCCEEDED(ht) ? dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, vptr,
                                                              (size_t)stride * sizeof(float))
                               : ht;
         }
         HRESULT h8 = SUCCEEDED(hd) ? dev->lpVtbl->EndScene(dev) : hd;
         HRESULT h9 = SUCCEEDED(h8) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : h8;
         printf("  tex[%d] %s: Begin/Clear/Op/Arg1/Arg2/AlOp/AlArg/Fvf+Tex/Draw+Stretch/End/Present = "
                "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
                i, g_tx_phases[i].name, (unsigned long)h1, (unsigned long)h2, (unsigned long)h3,
                (unsigned long)h4, (unsigned long)h5, (unsigned long)h6, (unsigned long)h7, (unsigned long)ht,
                (unsigned long)hd, (unsigned long)h8, (unsigned long)h9);
         test_hr(SUCCEEDED(h9), draw_nm, h9);
      }

      /* 防闪烁：每幅画面保持约 1.1 秒（至少 1 秒），期间没有别的变化；Linkr 截图在这 1.1 秒里做 */
      g_step = "tx_hold";
      pump_for_ms(TRI_HOLD_MS);

      g_step = "tx_read";
      {
         unsigned long got_in = 0, got_out = 0;
         HRESULT last = E_FAIL;
         int got = ff_read_two_points(dev, &got_in, &got_out, &last);
         int match = got && got_in == g_tx_phases[i].in_want && got_out == g_tx_phases[i].out_want;
         printf("  tx_read[%d] %s: in=(%d,%d) got=0x%08lx want=0x%08lx out=(%d,%d) got=0x%08lx want=0x%08lx "
                "match=%s\n",
                i, g_tx_phases[i].name, TRI_IN_X, TRI_IN_Y, got_in, g_tx_phases[i].in_want, TRI_OUT_X,
                TRI_OUT_Y, got_out, g_tx_phases[i].out_want, match ? "yes" : "no");
         if (!match && !got)
            printf("  tx_read[%d]: API failure hr=0x%08lx\n", i, (unsigned long)last);
         test_result(match, read_nm);
      }
   }

cleanup:
   /* 先隐藏再释放设备，窗口不会在销毁瞬间闪回别的颜色（-clear 同款顺序） */
   if (w)
      ShowWindow(w, SW_HIDE);
   if (dxt[0])
      dxt[0]->lpVtbl->Release(dxt[0]);
   if (dxt[1])
      dxt[1]->lpVtbl->Release(dxt[1]);
   if (dxt[2])
      dxt[2]->lpVtbl->Release(dxt[2]);
   if (strc_surf)
      strc_surf->lpVtbl->Release(strc_surf);
   if (strc)
      strc->lpVtbl->Release(strc);
   if (vol)
      vol->lpVtbl->Release(vol);
   if (cube)
      cube->lpVtbl->Release(cube);
   if (rtex_surf)
      rtex_surf->lpVtbl->Release(rtex_surf);
   if (rtex)
      rtex->lpVtbl->Release(rtex);
   if (bb)
      bb->lpVtbl->Release(bb);
   if (dev)
      dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -query：事件完成、已知三角形的遮挡计数、时间戳递增与频率 -------------------------------- */

/* 标准三角形的面积：顶点与 -tri 相同（像素 (72,180)、(184,180)、(128,76) 的中心），
   底 112 像素、高 104 像素，0.5*112*104 = 5824。像素中心采样与边规则让实际计数略少：
   电脑上（NVIDIA 原生 D3D9 与 D3D9On12 的 WARP）实测都是 5768，差 56（0.96%）。
   容差取 ±5%（±291），既容得下光栅化约定差，也判得出"整屏 65536"或"恒 0"的仿真实现。 */
#define Q_TRI_AREA 5824u
#define Q_TRI_TOL 291u
#define Q_POLL_MS 5000u /* 查询轮询的上限；GPU 卡住时按失败收，不拖看门狗 */

static const float g_q_tri[3][2] = { { 72.0f, 180.0f }, { 184.0f, 180.0f }, { 128.0f, 76.0f } };
static const float g_q_tri_out[3][2] = { { 300.0f, 300.0f }, { 400.0f, 300.0f }, { 350.0f, 200.0f } };

/* XYZRHW + DIFFUSE 顶点：x、y、z、rhw 四个 float 加一个 DWORD 颜色（同 -ff 的摆法） */
static void
q_verts(const float (*xy)[2], DWORD color, float out[3][5])
{
   int i;
   for (i = 0; i < 3; i++) {
      out[i][0] = xy[i][0];
      out[i][1] = xy[i][1];
      out[i][2] = 0.5f;
      out[i][3] = 1.0f;
      memcpy(&out[i][4], &color, sizeof(DWORD));
   }
}

static HRESULT
q_draw_tri(IDirect3DDevice9Ex *dev, const float (*xy)[2], DWORD color)
{
   float v[3][5];
   q_verts(xy, color, v);
   return dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLELIST, 1, v, sizeof(v[0]));
}

/* 轮询一个查询到完成：1 = S_OK，0 = 超时或出错（*last 给最后的返回码） */
static int
q_poll(IDirect3DQuery9 *q, void *data, DWORD size, DWORD *elapsed_ms, HRESULT *last)
{
   DWORD t0 = GetTickCount();
   for (;;) {
      HRESULT hr = q->lpVtbl->GetData(q, data, size, D3DGETDATA_FLUSH);
      if (elapsed_ms)
         *elapsed_ms = GetTickCount() - t0;
      if (hr == S_OK) {
         *last = hr;
         return 1;
      }
      if (hr != S_FALSE) {
         *last = hr;
         return 0;
      }
      if (GetTickCount() - t0 > Q_POLL_MS) {
         *last = hr;
         return 0;
      }
      Sleep(1);
   }
}

/* 前置没过时，-query 的各查询项从 q_queries 起全部 SKIP（q_window 单独记） */
static void
q_skip_rest(void)
{
   test_skip("q_queries");
   test_skip("q_event");
   test_skip("q_occl");
   test_skip("q_occl_zero");
   test_skip("q_ts_freq");
   test_skip("q_ts_inc");
   test_skip("q_read");
}

static void
run_query(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DQuery9 *ev = NULL, *oc = NULL, *oc0 = NULL, *t1 = NULL, *t2 = NULL, *fq = NULL;
   HRESULT hr = E_FAIL, last = E_FAIL;
   DWORD ms = 0;
   UINT64 ts1 = 0, ts2 = 0, freq = 0;
   int q_ok;

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("q_window");
      q_skip_rest();
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  query: %u adapters, running on adapter %u only\n", n, g_adapter);

   g_step = "q_window";
   w = make_probe_window("gpu-win d3d9probe query window", "d3d9probe -query");
   if (!w) {
      printf("ERROR: CreateWindowExA for the visible window failed gle=%lu\n", (unsigned long)GetLastError());
   } else {
      D3DPRESENT_PARAMETERS pp;
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      /* COPY：Present 之后后备缓冲内容保留，GetRenderTargetData 读回才有定义（DISCARD 不保证） */
      pp.SwapEffect = D3DSWAPEFFECT_COPY;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_UNKNOWN;
      pp.hDeviceWindow = w;
      hr = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev);
      printf("  adapter[%u]: CreateDeviceEx(HAL, copy, visible) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr, (void *)dev);
   }
   test_hr(SUCCEEDED(hr) && dev, "q_window", hr);
   if (!dev) {
      if (w) {
         ShowWindow(w, SW_HIDE);
         DestroyWindow(w);
      }
      q_skip_rest();
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 记录行（不是判据）：类型取值与轮询上限，板上对照 SDK 与 D3D9Query.h 的结果布局 */
   printf("  query: types EVENT=%d OCCLUSION=%d TIMESTAMP=%d TIMESTAMPFREQ=%d poll_timeout=%u ms\n",
          (int)D3DQUERYTYPE_EVENT, (int)D3DQUERYTYPE_OCCLUSION, (int)D3DQUERYTYPE_TIMESTAMP,
          (int)D3DQUERYTYPE_TIMESTAMPFREQ, Q_POLL_MS);

   g_step = "q_queries";
   {
      const struct {
         const char *nm;
         D3DQUERYTYPE ty;
         IDirect3DQuery9 **slot;
         DWORD want;
      } qdef[6] = {
         { "EVENT", D3DQUERYTYPE_EVENT, &ev, 4 },
         { "OCCLUSION", D3DQUERYTYPE_OCCLUSION, &oc, 4 },
         { "OCCLUSION", D3DQUERYTYPE_OCCLUSION, &oc0, 4 },
         { "TIMESTAMP", D3DQUERYTYPE_TIMESTAMP, &t1, 8 },
         { "TIMESTAMP", D3DQUERYTYPE_TIMESTAMP, &t2, 8 },
         { "TIMESTAMPFREQ", D3DQUERYTYPE_TIMESTAMPFREQ, &fq, 8 },
      };
      int i;
      q_ok = 1;
      for (i = 0; i < 6; i++) {
         DWORD sz = 0;
         hr = dev->lpVtbl->CreateQuery(dev, qdef[i].ty, qdef[i].slot);
         if (SUCCEEDED(hr) && *qdef[i].slot)
            sz = (*qdef[i].slot)->lpVtbl->GetDataSize(*qdef[i].slot);
         printf("  query: CreateQuery %s ty=%d hr=0x%08lx size=%lu want=%lu\n", qdef[i].nm, (int)qdef[i].ty,
                (unsigned long)hr, (unsigned long)sz, (unsigned long)qdef[i].want);
         if (FAILED(hr) || !*qdef[i].slot || sz != qdef[i].want)
            q_ok = 0;
      }
      test_result(q_ok, "q_queries");
   }
   if (!q_ok) {
      test_skip("q_event");
      test_skip("q_occl");
      test_skip("q_occl_zero");
      test_skip("q_ts_freq");
      test_skip("q_ts_inc");
      test_skip("q_read");
      goto cleanup;
   }

   /* 一帧静止画面：深灰底上一个绿三角形（与 -tri 的第一幅同位置）。同一帧上按提交次序发六个查询：
      ts1 → 遮挡统计段（标准三角形）→ 遮挡统计段（视口外，计 0）→ ts2 → freq → event。 */
   g_step = "q_scene";
   {
      HRESULT h[13];
      int k;
      memset(h, 0, sizeof(h));
      h[0] = dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, FALSE);
      h[1] = dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
      h[2] = dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
      h[3] = dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
      h[4] = dev->lpVtbl->SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
      /* 前五步按次序做，第一个失败就带着它的返回码往下走 */
      {
         HRESULT pre = h[0];
         for (k = 1; k < 5; k++) {
            if (SUCCEEDED(pre))
               pre = h[k];
         }
         h[5] = SUCCEEDED(pre) ? dev->lpVtbl->BeginScene(dev) : pre;
      }
      h[6] = SUCCEEDED(h[5]) ? dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, TRI_BG | 0xFF000000ul, 1.0f, 0)
                             : h[5];
      h[7] = SUCCEEDED(h[6]) ? t1->lpVtbl->Issue(t1, D3DISSUE_END) : h[6];
      h[8] = SUCCEEDED(h[7]) ? oc->lpVtbl->Issue(oc, D3DISSUE_BEGIN) : h[7];
      h[9] = SUCCEEDED(h[8]) ? q_draw_tri(dev, g_q_tri, 0xff00ff00ul) : h[8];
      h[10] = SUCCEEDED(h[9]) ? oc->lpVtbl->Issue(oc, D3DISSUE_END) : h[9];
      h[11] = SUCCEEDED(h[10]) ? oc0->lpVtbl->Issue(oc0, D3DISSUE_BEGIN) : h[10];
      h[12] = SUCCEEDED(h[11]) ? q_draw_tri(dev, g_q_tri_out, 0xffff0000ul) : h[11];
      printf("  query: scene Clear/ts1/occl-begin/draw/occl-end/zero-begin/zero-draw = "
             "0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx 0x%08lx\n",
             (unsigned long)h[6], (unsigned long)h[7], (unsigned long)h[8], (unsigned long)h[9],
             (unsigned long)h[10], (unsigned long)h[11], (unsigned long)h[12]);
      if (SUCCEEDED(h[12]))
         h[12] = oc0->lpVtbl->Issue(oc0, D3DISSUE_END);
      hr = SUCCEEDED(h[12]) ? t2->lpVtbl->Issue(t2, D3DISSUE_END) : h[12];
      /* TIMESTAMPFREQ 也要 Issue(END)：没发过的查询，运行时的 GetData 不进驱动就回 S_OK、出参不写
         （电脑上截运行时与驱动之间的调用实测：只有 CreateQuery，没有 IssueQuery/GetQueryData） */
      if (SUCCEEDED(hr))
         hr = fq->lpVtbl->Issue(fq, D3DISSUE_END);
      if (SUCCEEDED(hr))
         hr = ev->lpVtbl->Issue(ev, D3DISSUE_END);
      if (SUCCEEDED(hr))
         hr = dev->lpVtbl->EndScene(dev);
      if (SUCCEEDED(hr))
         hr = dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL);
      printf("  query: zero-end/ts2/freq/event/EndScene/Present hr=0x%08lx\n", (unsigned long)hr);
   }
   if (FAILED(hr)) {
      /* 场景没发完：查询都没提交，轮询只会白等，直接跳过（失败原因在上面那一行） */
      test_skip("q_event");
      test_skip("q_occl");
      test_skip("q_occl_zero");
      test_skip("q_ts_freq");
      test_skip("q_ts_inc");
      test_skip("q_read");
      goto cleanup;
   }

   /* 画面保持约 1.1 秒（防闪烁规则），期间正常泵消息；GPU 也可用这段时间完成 */
   pump_for_ms(TRI_HOLD_MS);

   /* 事件查询：Present 之后轮询到 S_OK，再按 DWORD 取一次（记录两种取法） */
   g_step = "q_event";
   {
      int done = q_poll(ev, NULL, 0, &ms, &last);
      DWORD dw = 0;
      HRESULT h2 = done ? ev->lpVtbl->GetData(ev, &dw, sizeof(dw), 0) : last;
      printf("  q_event: GetData(NULL,0,flush) %s after %lu ms hr=0x%08lx; GetData(dw,4,0) hr=0x%08lx dw=0x%lx\n",
             done ? "complete" : "not complete", (unsigned long)ms, (unsigned long)last, (unsigned long)h2,
             (unsigned long)dw);
      test_result(done && SUCCEEDED(h2), "q_event");
   }

   /* 遮挡计数：标准三角形应约 5824 像素；视口外的三角形必须是 0 */
   g_step = "q_occl";
   {
      DWORD got = 0;
      int done = q_poll(oc, &got, sizeof(got), &ms, &last);
      long d = (long)got - (long)Q_TRI_AREA;
      int good = done && d <= (long)Q_TRI_TOL && d >= -(long)Q_TRI_TOL;
      printf("  q_occl: count=%lu want=%lu tol=%lu delta=%ld after %lu ms hr=0x%08lx %s\n", (unsigned long)got,
             (unsigned long)Q_TRI_AREA, (unsigned long)Q_TRI_TOL, d, (unsigned long)ms, (unsigned long)last,
             good ? "ok" : (done ? "out of tolerance" : "query not complete"));
      test_result(good, "q_occl");
   }
   g_step = "q_occl_zero";
   {
      DWORD got = 0;
      int done = q_poll(oc0, &got, sizeof(got), &ms, &last);
      printf("  q_occl_zero: count=%lu want=0 after %lu ms hr=0x%08lx\n", (unsigned long)got, (unsigned long)ms,
             (unsigned long)last);
      test_result(done && got == 0, "q_occl_zero");
   }

   /* 时间戳频率：本驱动的时间戳是纳秒、频率每秒 10 亿。取不到合理频率只在 -9on12/-warp 下 SKIP。 */
   g_step = "q_ts_freq";
   {
      int done = q_poll(fq, &freq, sizeof(freq), &ms, &last);
      if (!done) {
         printf("  q_ts_freq: not complete after %lu ms hr=0x%08lx\n", (unsigned long)ms, (unsigned long)last);
         test_result(0, "q_ts_freq");
      } else if (freq < 1000ull || freq > 1000000000000ull) {
         printf("  q_ts_freq: freq=%llu (0x%llx) is not a plausible tick rate; the runtime or driver "
                "left the output unwritten\n",
                (unsigned long long)freq, (unsigned long long)freq);
         if (g_9on12) {
            printf("  q_ts_freq: SKIP under -9on12/-warp\n");
            test_skip("q_ts_freq");
         } else {
            test_result(0, "q_ts_freq");
         }
      } else {
         printf("  q_ts_freq: freq=%llu after %lu ms hr=0x%08lx\n", (unsigned long long)freq, (unsigned long)ms,
                (unsigned long)last);
         test_result(1, "q_ts_freq");
      }
   }

   /* 时间戳递增：第二个时间戳的取值必须大于第一个 */
   g_step = "q_ts_inc";
   {
      int d1 = q_poll(t1, &ts1, sizeof(ts1), &ms, &last);
      int d2 = q_poll(t2, &ts2, sizeof(ts2), &ms, &last);
      int good = d1 && d2 && ts2 > ts1;
      printf("  q_ts_inc: ts1=%llu ts2=%llu delta=%llu ticks after %lu ms hr=0x%08lx\n", (unsigned long long)ts1,
             (unsigned long long)ts2, (unsigned long long)(ts2 - ts1), (unsigned long)ms, (unsigned long)last);
      if (good && freq >= 1000ull && freq <= 1000000000000ull)
         printf("  q_ts_inc: delta in seconds = %.9f (freq=%llu)\n",
                (double)(ts2 - ts1) / (double)freq, (unsigned long long)freq);
      test_result(good, "q_ts_inc");
   }

   /* 画面读回：遮挡相画的标准三角形必须在，外点仍是深灰底 */
   g_step = "q_read";
   {
      const st_pt pts[2] = { { TRI_IN_X, TRI_IN_Y, 0x0000FF00ul }, { TRI_OUT_X, TRI_OUT_Y, TRI_BG } };
      unsigned long got[2] = { 0, 0 };
      HRESULT rh = E_FAIL;
      int ro = st_read_points(dev, pts, 2, got, &rh);
      int good = ro && got[0] == pts[0].want && got[1] == pts[1].want;
      printf("  q_read: in=(%d,%d) got=0x%08lx want=0x%08lx out=(%d,%d) got=0x%08lx want=0x%08lx match=%s\n",
             TRI_IN_X, TRI_IN_Y, got[0], pts[0].want, TRI_OUT_X, TRI_OUT_Y, got[1], pts[1].want,
             good ? "yes" : "no");
      if (!ro)
         printf("  q_read: API failure hr=0x%08lx\n", (unsigned long)rh);
      test_result(good, "q_read");
   }

cleanup:
   /* 先隐藏再释放设备，窗口不会在销毁瞬间闪回别的颜色（-clear 同款顺序） */
   if (w)
      ShowWindow(w, SW_HIDE);
   if (ev)
      ev->lpVtbl->Release(ev);
   if (oc)
      oc->lpVtbl->Release(oc);
   if (oc0)
      oc0->lpVtbl->Release(oc0);
   if (t1)
      t1->lpVtbl->Release(t1);
   if (t2)
      t2->lpVtbl->Release(t2);
   if (fq)
      fq->lpVtbl->Release(fq);
   if (dev)
      dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -share：D3D9Ex 共享纹理跨进程与 D3D11 双向打开 ------------------------------------------ */

#define SH_TEX_W 64u /* 单 mip、单面、无 MSAA 的 2D 纹理：本驱动能共享的形态 */
#define SH_TEX_H 64u
#define SH_CHILD_MAX 4096u

/* 四象限图样（内存序 B,G,R,A；任两象限至少一个通道差 ≥ 0x20，±1 容差下不可混）：
   左上黑、右上品红、左下青、右下蓝。 */
static const unsigned char g_sh_quad[4][4] = {
   { 0x00, 0x00, 0x00, 0xFF },
   { 0xF0, 0x10, 0x60, 0xFF },
   { 0x30, 0xB0, 0x10, 0xFF },
   { 0x00, 0x50, 0xE0, 0xFF },
};

static const unsigned char *
sh_quad_want(unsigned x, unsigned y, unsigned w, unsigned h)
{
   return g_sh_quad[(x >= w / 2 ? 1u : 0u) + (y >= h / 2 ? 2u : 0u)];
}

/* 逐像素比对（±1 容差）；回 1 全对，否则把首个坏像素写进 why */
static int
sh_compare_quad(const unsigned char *img, unsigned pitch, unsigned w, unsigned h, char *why, size_t whysz)
{
   unsigned x, y;
   why[0] = 0;
   for (y = 0; y < h; y++) {
      const unsigned char *row = img + (size_t)y * pitch;
      for (x = 0; x < w; x++) {
         const unsigned char *want = sh_quad_want(x, y, w, h);
         const unsigned char *got = row + (size_t)x * 4;
         int bad = 0, k;
         for (k = 0; k < 4; k++)
            if (abs((int)got[k] - (int)want[k]) > 1)
               bad = 1;
         if (bad) {
            snprintf(why, whysz, "first_bad=(%u,%u) got=%02x%02x%02x%02x want=%02x%02x%02x%02x", x, y, got[3],
                     got[2], got[1], got[0], want[3], want[2], want[1], want[0]);
            return 0;
         }
      }
   }
   return 1;
}

/* 用 Clear 把共享纹理填成四象限（不走着色器）；回 1 全成功，*step 记失败的调用名 */
static int
sh_fill_d3d9(IDirect3DDevice9Ex *dev, IDirect3DSurface9 *surf, const char **step, HRESULT *last)
{
   D3DCOLOR c[4];
   HRESULT hr;
   int i;
   for (i = 0; i < 4; i++)
      c[i] = D3DCOLOR_ARGB(g_sh_quad[i][3], g_sh_quad[i][2], g_sh_quad[i][1], g_sh_quad[i][0]);
   *step = "set_rt";
   hr = dev->lpVtbl->SetRenderTarget(dev, 0, surf);
   if (SUCCEEDED(hr)) {
      *step = "begin";
      hr = dev->lpVtbl->BeginScene(dev);
   }
   if (SUCCEEDED(hr)) {
      *step = "clear_full";
      hr = dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, c[0], 1.0f, 0);
   }
   for (i = 1; SUCCEEDED(hr) && i < 4; i++) {
      D3DRECT r;
      r.x1 = (i & 1) ? (LONG)(SH_TEX_W / 2) : 0;
      r.x2 = (i & 1) ? (LONG)SH_TEX_W : (LONG)(SH_TEX_W / 2);
      r.y1 = (i & 2) ? (LONG)(SH_TEX_H / 2) : 0;
      r.y2 = (i & 2) ? (LONG)SH_TEX_H : (LONG)(SH_TEX_H / 2);
      *step = "clear_rect";
      hr = dev->lpVtbl->Clear(dev, 1, &r, D3DCLEAR_TARGET, c[i], 1.0f, 0);
   }
   if (SUCCEEDED(hr)) {
      *step = "end";
      hr = dev->lpVtbl->EndScene(dev);
   }
   *last = hr;
   return SUCCEEDED(hr);
}

/* 把一张 D3D9 表面拷到系统内存并逐像素比对四象限；回 1 全对。失败原因写 why。
   读的是 GetRenderTargetData（pfnBlt 路径），不是 LockRect：DEFAULT 池的纹理不能锁。 */
static int
sh_read_quad(IDirect3DDevice9Ex *dev, IDirect3DSurface9 *surf, char *why, size_t whysz, HRESULT *last)
{
   D3DSURFACE_DESC d;
   IDirect3DSurface9 *mem = NULL;
   HRESULT h1, h2, h3;
   int ok = 0;
   memset(&d, 0, sizeof(d));
   *last = E_FAIL;
   h1 = surf ? surf->lpVtbl->GetDesc(surf, &d) : E_POINTER;
   h2 = SUCCEEDED(h1)
           ? dev->lpVtbl->CreateOffscreenPlainSurface(dev, d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM,
                                                      &mem, NULL)
           : h1;
   h3 = SUCCEEDED(h2) ? dev->lpVtbl->GetRenderTargetData(dev, surf, mem) : h2;
   *last = h3;
   if (SUCCEEDED(h3)) {
      if (d.Format != D3DFMT_X8R8G8B8 && d.Format != D3DFMT_A8R8G8B8) {
         snprintf(why, whysz, "format=0x%08lx is neither X8R8G8B8 nor A8R8G8B8", (unsigned long)d.Format);
      } else {
         D3DLOCKED_RECT lr;
         HRESULT h4 = mem->lpVtbl->LockRect(mem, &lr, NULL, D3DLOCK_READONLY);
         *last = h4;
         if (SUCCEEDED(h4)) {
            ok = sh_compare_quad((const unsigned char *)lr.pBits, (unsigned)lr.Pitch, d.Width, d.Height, why,
                                 whysz);
            mem->lpVtbl->UnlockRect(mem);
         } else {
            snprintf(why, whysz, "LockRect hr=0x%08lx", (unsigned long)h4);
         }
      }
   } else {
      snprintf(why, whysz, "GetRenderTargetData hr=0x%08lx", (unsigned long)h3);
   }
   if (mem)
      mem->lpVtbl->Release(mem);
   return ok;
}

/* D3D11 只经 LoadLibraryA("d3d11.dll") 动态取 D3D11CreateDevice：探针的链接行不因 -share 改变 */
typedef HRESULT(WINAPI *PFN_D3D11_CREATE_DEVICE)(IDXGIAdapter *, D3D_DRIVER_TYPE, HMODULE, UINT,
                                                 const D3D_FEATURE_LEVEL *, UINT, UINT, ID3D11Device **,
                                                 D3D_FEATURE_LEVEL *, ID3D11DeviceContext **);
static HMODULE g_d3d11_module;
static PFN_D3D11_CREATE_DEVICE g_d3d11_create;

static int
sh_load_d3d11(void)
{
   if (!g_d3d11_module) {
      g_d3d11_module = LoadLibraryA("d3d11.dll");
      if (g_d3d11_module)
         g_d3d11_create = (PFN_D3D11_CREATE_DEVICE)(void *)(uintptr_t)GetProcAddress(g_d3d11_module,
                                                                            "D3D11CreateDevice");
   }
   return g_d3d11_create != NULL;
}

/* D3D11 一侧选与 D3D9 设备同一块 GPU 的 DXGI 适配器：先按 D3D9 适配器标识的厂商号与设备号找，对不上
   再按描述串找。-9on12/-warp 同样按标识找：D3D9 设备真在 WARP 上时标识就是 Microsoft Basic Render Driver
   （0x1414/0x008c），DXGI 的枚举里有同一个适配器；电脑上 -warp 的 D3D9 设备可能落在独立显卡上
   （D3D9On12 没接管），这时固定用 WARP 会让两边不在同一块 GPU 上。不按 D3D9 的适配器 LUID 找：板上
   D3D9 适配器的 LUID 可能是显示专用适配器（Microsoft Basic Display）的，DXGI 把它报成 Microsoft Basic
   Render Driver，按它找会让 D3D11 一侧落到 WARP 上。找不到时回 NULL，原因写进 why（调用方据此判 SKIP）。 */
static IDXGIAdapter *
sh_pick_adapter(const D3DADAPTER_IDENTIFIER9 *id9, char *desc, size_t descsz, const char **how, char *why,
                size_t whysz)
{
   IDXGIFactory1 *f1 = NULL;
   IDXGIAdapter *found = NULL;
   IDXGIAdapter *by_name = NULL;
   HRESULT hr;
   desc[0] = 0;
   *how = "none";
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&f1);
   if (FAILED(hr) || !f1) {
      snprintf(why, whysz, "CreateDXGIFactory1 hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   for (UINT i = 0;; i++) {
      IDXGIAdapter *a = NULL;
      DXGI_ADAPTER_DESC d;
      char name[sizeof(d.Description)];
      if (f1->lpVtbl->EnumAdapters(f1, i, &a) != S_OK)
         break;
      memset(&d, 0, sizeof(d));
      a->lpVtbl->GetDesc(a, &d);
      snprintf(name, sizeof(name), "%ls", d.Description);
      printf("  share: dxgi adapter[%u] luid=%08lx:%08lx vendor=0x%04x device=0x%04x desc=\"%s\"\n", i,
             (unsigned long)d.AdapterLuid.HighPart, (unsigned long)d.AdapterLuid.LowPart, d.VendorId, d.DeviceId,
             name);
      if (!found && d.VendorId == id9->VendorId && d.DeviceId == id9->DeviceId) {
         found = a;
         *how = "vendor+device";
      } else if (!by_name && _stricmp(name, id9->Description) == 0) {
         by_name = a;
      } else {
         a->lpVtbl->Release(a);
      }
   }
   if (!found && by_name) {
      found = by_name;
      by_name = NULL;
      *how = "description";
   }
   if (by_name)
      by_name->lpVtbl->Release(by_name);
   if (!found)
      snprintf(why, whysz, "no DXGI adapter with vendor=0x%04lx device=0x%04lx or desc=\"%s\" (the D3D9 adapter[%u])",
               (unsigned long)id9->VendorId, (unsigned long)id9->DeviceId, id9->Description, g_adapter);
   if (found) {
      DXGI_ADAPTER_DESC d;
      memset(&d, 0, sizeof(d));
      found->lpVtbl->GetDesc(found, &d);
      snprintf(desc, descsz, "%ls", d.Description);
   }
   f1->lpVtbl->Release(f1);
   return found;
}

/* 回 1 = 建成；0 = 建设备失败（判 FAIL）；-1 = 找不到与 D3D9 同一块 GPU 的 DXGI 适配器（判 SKIP）。
   原因都写进 why。 */
static int
sh_make_d3d11(const D3DADAPTER_IDENTIFIER9 *id9, const LUID *luid, ID3D11Device **dev, ID3D11DeviceContext **ctx,
              char *why, size_t whysz)
{
   D3D_FEATURE_LEVEL fls[4] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                D3D_FEATURE_LEVEL_10_0 };
   D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_10_0;
   IDXGIAdapter *ad = NULL;
   char desc[160];
   const char *how = "none";
   HRESULT hr;
   if (!sh_load_d3d11()) {
      snprintf(why, whysz, "LoadLibrary(d3d11.dll) or D3D11CreateDevice failed gle=%lu",
               (unsigned long)GetLastError());
      return 0;
   }
   ad = sh_pick_adapter(id9, desc, sizeof(desc), &how, why, whysz);
   printf("  share: d3d11 adapter=\"%s\" match=%s (d3d9 adapter[%u] vendor=0x%04lx device=0x%04lx luid %08lx:%08lx)\n",
          desc[0] ? desc : "(none)", how, g_adapter, (unsigned long)id9->VendorId, (unsigned long)id9->DeviceId,
          (unsigned long)luid->HighPart, (unsigned long)luid->LowPart);
   if (!ad)
      return -1;
   hr = g_d3d11_create(ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, 0, fls, 4, D3D11_SDK_VERSION, dev, &got, ctx);
   printf("  share: D3D11CreateDevice hr=0x%08lx fl=0x%x dev=%p ctx=%p\n", (unsigned long)hr, (unsigned)got,
          (void *)*dev, (void *)*ctx);
   ad->lpVtbl->Release(ad);
   if (FAILED(hr) || !*dev || !*ctx) {
      snprintf(why, whysz, "D3D11CreateDevice hr=0x%08lx", (unsigned long)hr);
      return 0;
   }
   return 1;
}

/* D3D11On12CreateDevice 也从同一个 d3d11.dll 动态取（写法同 D3D11CreateDevice）：探针的链接行
   不因 -share 改变，D3D11On12 也不是每个系统都有。回 1 = 取到 */
typedef HRESULT(WINAPI *PFN_D3D11ON12_CREATE_DEVICE)(IUnknown *, UINT, const D3D_FEATURE_LEVEL *, UINT,
                                                     IUnknown *const *, UINT, UINT, ID3D11Device **,
                                                     ID3D11DeviceContext **, D3D_FEATURE_LEVEL *);
static PFN_D3D11ON12_CREATE_DEVICE g_d3d11on12_create;

static int
sh_load_d3d11on12(void)
{
   if (!sh_load_d3d11() && !g_d3d11_module)
      return 0;
   if (!g_d3d11on12_create)
      g_d3d11on12_create =
          (PFN_D3D11ON12_CREATE_DEVICE)(void *)(uintptr_t)GetProcAddress(g_d3d11_module, "D3D11On12CreateDevice");
   return g_d3d11on12_create != NULL;
}

/* 在 D3D9 设备所在的 GPU 上建 D3D12 设备、直接队列与 D3D11On12 设备：D3D12 建的共享纹理要经映射层
   以旧式句柄交出来才有运行时私有数据，这一层由 D3D11On12 担任。适配器选法与 D3D11 一侧相同
   （sh_pick_adapter）。
   回 1 = 建成；0 = 建设备失败（判 FAIL，原因写进 why）；-1 = 这一项不适用（判 SKIP，原因整句写进
   skip）。skip 写的是 SKIP 行 reason= 之后的部分，与其余 SKIP 行同口径。 */
static int
sh_make_d3d12on12(const D3DADAPTER_IDENTIFIER9 *id9, ID3D12Device **dev12, ID3D12CommandQueue **queue,
                  ID3D11Device **dev11, ID3D11DeviceContext **ctx, char *skip, size_t skipsz, char *why,
                  size_t whysz)
{
   static const D3D_FEATURE_LEVEL fls[1] = { D3D_FEATURE_LEVEL_11_0 };
   D3D12_COMMAND_QUEUE_DESC qd;
   D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_11_0;
   IUnknown *queues[1];
   IDXGIAdapter *ad = NULL;
   char desc[160];
   char rwhy[256];
   const char *how = "none";
   HRESULT hr;

   *dev12 = NULL;
   *queue = NULL;
   *dev11 = NULL;
   *ctx = NULL;
   skip[0] = 0;
   ad = sh_pick_adapter(id9, desc, sizeof(desc), &how, rwhy, sizeof(rwhy));
   if (!ad) {
      snprintf(skip, skipsz, "no-dxgi-adapter-for-the-d3d9-gpu (%s)", rwhy);
      return -1;
   }
   hr = D3D12CreateDevice((IUnknown *)ad, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)dev12);
   printf("  share: D3D12CreateDevice(\"%s\" match=%s) hr=0x%08lx dev=%p\n", desc, how, (unsigned long)hr,
          (void *)*dev12);
   ad->lpVtbl->Release(ad);
   if (FAILED(hr) || !*dev12) {
      snprintf(skip, skipsz, "no-d3d12-device hr=0x%08lx", (unsigned long)hr);
      return -1;
   }
   memset(&qd, 0, sizeof(qd));
   qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
   hr = (*dev12)->lpVtbl->CreateCommandQueue(*dev12, &qd, &IID_ID3D12CommandQueue, (void **)queue);
   printf("  share: D3D12 CreateCommandQueue(DIRECT) hr=0x%08lx queue=%p\n", (unsigned long)hr, (void *)*queue);
   if (FAILED(hr) || !*queue) {
      snprintf(why, whysz, "D3D12 CreateCommandQueue hr=0x%08lx", (unsigned long)hr);
      return 0;
   }
   if (!sh_load_d3d11on12()) {
      hr = HRESULT_FROM_WIN32((DWORD)GetLastError());
      printf("  share: d3d11.dll has no D3D11On12CreateDevice gle=%lu\n", (unsigned long)GetLastError());
      snprintf(skip, skipsz, "no-d3d11on12 hr=0x%08lx", (unsigned long)hr);
      return -1;
   }
   queues[0] = (IUnknown *)*queue;
   hr = g_d3d11on12_create((IUnknown *)*dev12, D3D11_CREATE_DEVICE_BGRA_SUPPORT, fls, 1, queues, 1, 0, dev11, ctx,
                           &got);
   printf("  share: D3D11On12CreateDevice hr=0x%08lx fl=0x%x dev=%p ctx=%p\n", (unsigned long)hr, (unsigned)got,
          (void *)*dev11, (void *)*ctx);
   if (FAILED(hr) || !*dev11 || !*ctx) {
      snprintf(skip, skipsz, "no-d3d11on12 hr=0x%08lx", (unsigned long)hr);
      return -1;
   }
   return 1;
}

/* 共享句柄的内核侧记录（诊断，不判）：在 D3D9 适配器上另建一个 D3DKMT 设备，对共享句柄做一次
   D3DKMTQueryResourceInfo 与 D3DKMTOpenResource，打出运行时私有数据、驱动的资源级私有数据、全部
   分配私有数据的大小与分配数，再打运行时私有数据与资源级私有数据的前若干个 DWORD，最后关掉。
   这样做的原因：D3D9 运行时打开别的 API 建的共享资源时，先在内核里打开，再按运行时私有数据核对
   宽、高、格式等字段，不合就关掉、回 E_INVALIDARG，根本不调用户态驱动的 OpenResource。驱动日志
   里看不到这一步，只能拿这一行与电脑上同一操作的输出逐字段对照。D3DKMT 函数从 gdi32.dll 动态取，
   取不到时打一行原因后返回。
   print 为 0 时一行都不打，供只写一行记录的调用方自己拼行；head 非空时把运行时私有数据的前 nhead
   个 DWORD 抄进 head（读不到或不足的补 0）。回 1 = 读到了运行时私有数据。 */
typedef NTSTATUS(APIENTRY *sh_kmt_fn)(void *);

static sh_kmt_fn
sh_kmt_proc(HMODULE gdi, const char *name)
{
   return gdi ? (sh_kmt_fn)(void *)GetProcAddress(gdi, name) : NULL;
}

static void
sh_kmt_print_dwords(const char *tag, const char *what, const void *data, UINT size, UINT max_dwords)
{
   const unsigned char *p = (const unsigned char *)data;
   UINT n = size / 4, i;
   if (n > max_dwords)
      n = max_dwords;
   printf("  share: kmt %s %s[%u B]:", tag, what, size);
   for (i = 0; i < n; i++) {
      DWORD v;
      memcpy(&v, p + i * 4, sizeof(v));
      printf(" %08lx", (unsigned long)v);
   }
   printf("%s\n", size / 4 > n ? " ..." : "");
}

static int
sh_kmt_dump(const char *tag, const LUID *luid, HANDLE global, int print, DWORD *head, UINT nhead)
{
   HMODULE gdi = GetModuleHandleA("gdi32.dll");
   sh_kmt_fn open_luid = sh_kmt_proc(gdi, "D3DKMTOpenAdapterFromLuid");
   sh_kmt_fn create_dev = sh_kmt_proc(gdi, "D3DKMTCreateDevice");
   sh_kmt_fn query = sh_kmt_proc(gdi, "D3DKMTQueryResourceInfo");
   sh_kmt_fn open_res = sh_kmt_proc(gdi, "D3DKMTOpenResource");
   sh_kmt_fn destroy_alloc = sh_kmt_proc(gdi, "D3DKMTDestroyAllocation");
   sh_kmt_fn destroy_dev = sh_kmt_proc(gdi, "D3DKMTDestroyDevice");
   sh_kmt_fn close_ad = sh_kmt_proc(gdi, "D3DKMTCloseAdapter");
   D3DKMT_OPENADAPTERFROMLUID oa;
   D3DKMT_CREATEDEVICE cd;
   D3DKMT_QUERYRESOURCEINFO qi;
   NTSTATUS st;
   int got = 0;

   if (head)
      memset(head, 0, nhead * sizeof(*head));
   if (!open_luid || !create_dev || !query || !open_res || !destroy_alloc || !destroy_dev || !close_ad) {
      if (print)
         printf("  share: kmt %s skipped reason=gdi32-d3dkmt-export-missing\n", tag);
      return 0;
   }
   memset(&oa, 0, sizeof(oa));
   oa.AdapterLuid = *luid;
   st = open_luid(&oa);
   if (st != 0) {
      if (print)
         printf("  share: kmt %s D3DKMTOpenAdapterFromLuid(%08lx:%08lx) nt=0x%08lx\n", tag,
                (unsigned long)luid->HighPart, (unsigned long)luid->LowPart, (unsigned long)st);
      return 0;
   }
   memset(&cd, 0, sizeof(cd));
   cd.hAdapter = oa.hAdapter;
   st = create_dev(&cd);
   if (st != 0) {
      D3DKMT_CLOSEADAPTER ca;
      if (print)
         printf("  share: kmt %s D3DKMTCreateDevice nt=0x%08lx\n", tag, (unsigned long)st);
      ca.hAdapter = oa.hAdapter;
      close_ad(&ca);
      return 0;
   }
   memset(&qi, 0, sizeof(qi));
   qi.hDevice = cd.hDevice;
   qi.hGlobalShare = (D3DKMT_HANDLE)(UINT_PTR)global;
   st = query(&qi);
   if (print)
      printf("  share: kmt %s handle=0x%llx query nt=0x%08lx runtime=%u total=%u resource=%u allocations=%u\n",
             tag, (unsigned long long)(uintptr_t)global, (unsigned long)st, qi.PrivateRuntimeDataSize,
             qi.TotalPrivateDriverDataSize, qi.ResourcePrivateDriverDataSize, qi.NumAllocations);
   if (st == 0 && qi.NumAllocations >= 1 && qi.NumAllocations <= 16) {
      void *runtime = calloc(1, qi.PrivateRuntimeDataSize + 4);
      void *resource = calloc(1, qi.ResourcePrivateDriverDataSize + 4);
      void *total = calloc(1, qi.TotalPrivateDriverDataSize + 4);
      D3DDDI_OPENALLOCATIONINFO *oai = (D3DDDI_OPENALLOCATIONINFO *)calloc(qi.NumAllocations, sizeof(*oai));
      if (runtime && resource && total && oai) {
         D3DKMT_OPENRESOURCE orr;
         memset(&orr, 0, sizeof(orr));
         orr.hDevice = cd.hDevice;
         orr.hGlobalShare = qi.hGlobalShare;
         orr.NumAllocations = qi.NumAllocations;
         orr.pOpenAllocationInfo = oai;
         orr.pPrivateRuntimeData = runtime;
         orr.PrivateRuntimeDataSize = qi.PrivateRuntimeDataSize;
         orr.pResourcePrivateDriverData = resource;
         orr.ResourcePrivateDriverDataSize = qi.ResourcePrivateDriverDataSize;
         orr.pTotalPrivateDriverDataBuffer = total;
         orr.TotalPrivateDriverDataBufferSize = qi.TotalPrivateDriverDataSize;
         st = open_res(&orr);
         if (print)
            printf("  share: kmt %s open nt=0x%08lx allocation0 private=%u\n", tag, (unsigned long)st,
                   st == 0 ? oai[0].PrivateDriverDataSize : 0);
         if (st == 0) {
            D3DKMT_DESTROYALLOCATION da;
            UINT have = qi.PrivateRuntimeDataSize / 4;
            if (print) {
               sh_kmt_print_dwords(tag, "runtime", runtime, qi.PrivateRuntimeDataSize, 32);
               sh_kmt_print_dwords(tag, "resource", resource, qi.ResourcePrivateDriverDataSize, 16);
            }
            if (head)
               memcpy(head, runtime, (have < nhead ? have : nhead) * sizeof(*head));
            got = 1;
            memset(&da, 0, sizeof(da));
            da.hDevice = cd.hDevice;
            da.hResource = orr.hResource;
            destroy_alloc(&da);
         }
      } else if (print) {
         printf("  share: kmt %s open skipped reason=out-of-memory\n", tag);
      }
      free(oai);
      free(total);
      free(resource);
      free(runtime);
   }
   {
      D3DKMT_DESTROYDEVICE dd;
      D3DKMT_CLOSEADAPTER ca;
      dd.hDevice = cd.hDevice;
      destroy_dev(&dd);
      ca.hAdapter = oa.hAdapter;
      close_ad(&ca);
   }
   return got;
}

/* 只绑 RENDER_TARGET 的 D3D11 共享纹理交 D3D9 打开。
   D3D11 运行时只在绑定恰为 RENDER_TARGET|SHADER_RESOURCE，或内核驱动声明了 DisplayableSupported
   （WDDM 3.0 的可显示分配能力）时，才在运行时私有数据的第 3～6 个 DWORD 写宽、高、格式与数组长；
   这四项为 0 时 D3D9 运行时在调驱动之前回 E_INVALIDARG（0x80070057）。判定：D3D11 设备查
   D3D11_FEATURE_DISPLAYABLE，DisplayableTexture=1 且不在 -9on12/-warp 下（D3D9On12 的共享句柄不是
   D3DKMT 旧式句柄，打开失败是已知限制、不是驱动的问题）时，打开成功与否计入 pass/fail（判据
   sh_rt_only）；为 0、查不到或 -9on12/-warp 下只记一行、不判（与声明前相同）。记录行带运行时私有
   数据前 6 个 DWORD，看第 3～6 个是否为 0 即可对照。step 是走到的最后一步（create / handle / open）。 */
static void
sh_rt_only_record(IDirect3DDevice9Ex *dev, ID3D11Device *d11, const LUID *luid)
{
   D3D11_TEXTURE2D_DESC td;
   D3D11_FEATURE_DATA_DISPLAYABLE disp;
   ID3D11Texture2D *t11 = NULL;
   IDXGIResource *res = NULL;
   IDirect3DTexture9 *t9 = NULL;
   HANDLE h11 = NULL;
   DWORD head[6];
   char rt[64]; /* 6 个 "%08lx" 加 5 个空格 */
   const char *step = "create";
   const char *note;
   HRESULT hr, hrf;
   int counted;

   memset(&disp, 0, sizeof(disp));
   hrf = d11->lpVtbl->CheckFeatureSupport(d11, D3D11_FEATURE_DISPLAYABLE, &disp, sizeof(disp));
   counted = SUCCEEDED(hrf) && disp.DisplayableTexture && !g_9on12 && !g_warp;

   strcpy(rt, "n/a");
   memset(&td, 0, sizeof(td));
   td.Width = SH_TEX_W;
   td.Height = SH_TEX_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET;
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
   hr = d11->lpVtbl->CreateTexture2D(d11, &td, NULL, &t11);
   if (SUCCEEDED(hr) && t11) {
      step = "handle";
      hr = t11->lpVtbl->QueryInterface(t11, &IID_IDXGIResource, (void **)&res);
      if (SUCCEEDED(hr) && res) {
         hr = res->lpVtbl->GetSharedHandle(res, &h11);
         res->lpVtbl->Release(res);
      }
   }
   if (SUCCEEDED(hr) && h11) {
      HANDLE href = h11;
      if (sh_kmt_dump("d3d11-rt-only", luid, h11, 0, head, 6))
         snprintf(rt, sizeof(rt), "%08lx %08lx %08lx %08lx %08lx %08lx", (unsigned long)head[0],
                  (unsigned long)head[1], (unsigned long)head[2], (unsigned long)head[3], (unsigned long)head[4],
                  (unsigned long)head[5]);
      step = "open";
      hr = dev->lpVtbl->CreateTexture(dev, SH_TEX_W, SH_TEX_H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                      D3DPOOL_DEFAULT, &t9, &href);
   }
   note = counted ? "(counted; the D3D11 device reports DisplayableTexture=1)"
                  : "(not counted; RENDER_TARGET-only textures need the kernel driver to declare "
                    "DisplayableSupported)";
   printf("  share: record d3d11 bind=0x%x D3D9 open step=%s hr=0x%08lx runtime[0..5]=%s %s\n",
          (unsigned)td.BindFlags, step, (unsigned long)hr, rt, note);
   if (counted)
      test_result(SUCCEEDED(hr) && t9 != NULL, "sh_rt_only");
   if (t9)
      t9->lpVtbl->Release(t9);
   if (t11)
      t11->lpVtbl->Release(t11);
}

/* 等 D3D11 的命令做完再交给 D3D9 读：跨 API 之间没有隐式同步（电脑上实测不等会读到全 0） */
static int
sh_d3d11_wait(ID3D11Device *dev, ID3D11DeviceContext *ctx, HRESULT *last)
{
   D3D11_QUERY_DESC qd;
   ID3D11Query *q = NULL;
   HRESULT hr;
   DWORD t0;
   memset(&qd, 0, sizeof(qd));
   qd.Query = D3D11_QUERY_EVENT;
   hr = dev->lpVtbl->CreateQuery(dev, &qd, &q);
   if (FAILED(hr) || !q) {
      ctx->lpVtbl->Flush(ctx);
      *last = hr;
      return 0;
   }
   ctx->lpVtbl->End(ctx, (ID3D11Asynchronous *)q);
   ctx->lpVtbl->Flush(ctx);
   t0 = GetTickCount();
   for (;;) {
      BOOL done = FALSE;
      hr = ctx->lpVtbl->GetData(ctx, (ID3D11Asynchronous *)q, &done, sizeof(done), 0);
      if (hr == S_OK)
         break;
      if (hr != S_FALSE || GetTickCount() - t0 > Q_POLL_MS)
         break;
      Sleep(1);
   }
   q->lpVtbl->Release(q);
   *last = hr;
   return hr == S_OK;
}

/* D3D11 侧画同样四象限：32x32 纯色纹理（init data）逐个 CopySubresourceRegion 进四个象限 */
static int
sh_fill_d3d11(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const char **step,
              HRESULT *last)
{
   int i;
   for (i = 0; i < 4; i++) {
      unsigned char solid[32 * 32 * 4];
      D3D11_TEXTURE2D_DESC sd;
      D3D11_SUBRESOURCE_DATA id;
      ID3D11Texture2D *one = NULL;
      HRESULT hr;
      int p;
      for (p = 0; p < 32 * 32; p++)
         memcpy(solid + 4 * p, g_sh_quad[i], 4);
      memset(&sd, 0, sizeof(sd));
      sd.Width = 32;
      sd.Height = 32;
      sd.MipLevels = 1;
      sd.ArraySize = 1;
      sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
      sd.SampleDesc.Count = 1;
      sd.Usage = D3D11_USAGE_DEFAULT;
      memset(&id, 0, sizeof(id));
      id.pSysMem = solid;
      id.SysMemPitch = 32 * 4;
      *step = "create_solid";
      hr = dev->lpVtbl->CreateTexture2D(dev, &sd, &id, &one);
      if (FAILED(hr) || !one) {
         *last = hr;
         return 0;
      }
      *step = "copy_subresource";
      ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)tex, 0, (i & 1) ? 32 : 0, (i & 2) ? 32 : 0, 0,
                                         (ID3D11Resource *)one, 0, NULL);
      one->lpVtbl->Release(one);
   }
   *step = "fill_done";
   *last = S_OK;
   return 1;
}

/* D3D11 侧读回：拷到 STAGING、Map、逐像素比对 */
static int
sh_read_d3d11(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, char *why, size_t whysz,
              HRESULT *last)
{
   D3D11_TEXTURE2D_DESC d, sd;
   ID3D11Texture2D *st = NULL;
   D3D11_MAPPED_SUBRESOURCE mr;
   HRESULT hr;
   int ok = 0;
   memset(&d, 0, sizeof(d));
   tex->lpVtbl->GetDesc(tex, &d);
   sd = d;
   sd.Usage = D3D11_USAGE_STAGING;
   sd.BindFlags = 0;
   sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   sd.MiscFlags = 0;
   hr = dev->lpVtbl->CreateTexture2D(dev, &sd, NULL, &st);
   if (FAILED(hr) || !st) {
      snprintf(why, whysz, "staging CreateTexture2D hr=0x%08lx", (unsigned long)hr);
      *last = hr;
      return 0;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)st, (ID3D11Resource *)tex);
   memset(&mr, 0, sizeof(mr));
   hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &mr);
   if (SUCCEEDED(hr)) {
      ok = sh_compare_quad((const unsigned char *)mr.pData, mr.RowPitch, d.Width, d.Height, why, whysz);
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st, 0);
   } else {
      snprintf(why, whysz, "staging Map hr=0x%08lx", (unsigned long)hr);
   }
   *last = hr;
   st->lpVtbl->Release(st);
   return ok;
}

/* 子进程输出：非阻塞收到 out（管道满时不会把父进程拖住）；out 装不下时丢开头留尾巴 */
static void
sh_drain_pipe(HANDLE rd, char *out, size_t outsz, size_t *len, size_t *dropped)
{
   char buf[1024];
   DWORD avail = 0, n = 0;
   while (PeekNamedPipe(rd, NULL, 0, NULL, &avail, NULL) && avail > 0 &&
          ReadFile(rd, buf, avail < (DWORD)sizeof(buf) ? avail : (DWORD)sizeof(buf), &n, NULL) && n > 0) {
      if ((size_t)n > outsz - 1 - *len) {
         size_t drop = *len + (size_t)n - (outsz - 1);
         memmove(out, out + drop, *len - drop);
         *len -= drop;
         *dropped += drop;
      }
      memcpy(out + *len, buf, (size_t)n);
      *len += (size_t)n;
   }
   out[*len] = 0;
}

/* 起子进程（命令行 = 本 exe + args），stdout/stderr 接匿名管道；限时收割。
   回 0 = 子进程起来了、退出码在 *code；回 -1 = 进程起不来、*gle 给原因。 */
static int
sh_spawn_child(const char *args, char *out, size_t outsz, DWORD *code, DWORD *gle)
{
   HANDLE rd = NULL, wr = NULL;
   LPPROC_THREAD_ATTRIBUTE_LIST al = NULL;
   SIZE_T asz = 0;
   int al_ok = 0;
   char exe[MAX_PATH] = "d3d9probe.exe";
   char cmd[MAX_PATH + 320];
   STARTUPINFOEXA si;
   PROCESS_INFORMATION pi;
   DWORD deadline = g_timeout_ms > 15000 ? g_timeout_ms - 10000 : 15000;
   DWORD t0;
   size_t len = 0, dropped = 0;

   *code = (DWORD)-1;
   out[0] = 0;
   memset(&si, 0, sizeof(si));
   memset(&pi, 0, sizeof(pi));
   if (!CreatePipe(&rd, &wr, NULL, 0) || !SetHandleInformation(wr, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
      goto fail;
   InitializeProcThreadAttributeList(NULL, 1, 0, &asz); /* 只取大小（按约定回 FALSE） */
   al = (LPPROC_THREAD_ATTRIBUTE_LIST)malloc(asz);
   if (al == NULL || !InitializeProcThreadAttributeList(al, 1, 0, &asz))
      goto fail;
   al_ok = 1;
   if (!UpdateProcThreadAttribute(al, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &wr, sizeof(wr), NULL, NULL))
      goto fail;
   GetModuleFileNameA(NULL, exe, (DWORD)sizeof(exe));
   snprintf(cmd, sizeof(cmd), "\"%s\" %s", exe, args);
   si.StartupInfo.cb = sizeof(si);
   si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
   si.StartupInfo.hStdOutput = wr;
   si.StartupInfo.hStdError = wr;
   si.lpAttributeList = al;
   if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT, NULL, NULL, &si.StartupInfo,
                       &pi))
      goto fail;
   DeleteProcThreadAttributeList(al);
   free(al);
   al = NULL;
   al_ok = 0;
   CloseHandle(wr);
   wr = NULL;
   CloseHandle(pi.hThread);

   t0 = GetTickCount();
   while (WaitForSingleObject(pi.hProcess, 10) == WAIT_TIMEOUT) {
      sh_drain_pipe(rd, out, outsz, &len, &dropped);
      if (GetTickCount() - t0 > deadline) {
         TerminateProcess(pi.hProcess, EXIT_TIMEOUT);
         WaitForSingleObject(pi.hProcess, 5000);
         break;
      }
   }
   sh_drain_pipe(rd, out, outsz, &len, &dropped); /* 子进程已退：剩下的都在管道里 */
   GetExitCodeProcess(pi.hProcess, code);
   printf("  share: child pid=%lu deadline=%lu ms exit=0x%lx\n", (unsigned long)pi.dwProcessId,
          (unsigned long)deadline, (unsigned long)*code);
   if (dropped)
      printf("  share: child output: first %llu bytes dropped, last %llu kept\n", (unsigned long long)dropped,
             (unsigned long long)len);
   CloseHandle(rd);
   CloseHandle(pi.hProcess);
   return 0;

fail:
   *gle = GetLastError();
   if (al_ok)
      DeleteProcThreadAttributeList(al);
   free(al);
   if (wr)
      CloseHandle(wr);
   if (rd)
      CloseHandle(rd);
   return -1;
}

/* 子进程输出逐行加 "    child: " 前缀转印；回 1 = 有关键行 SHARECHILD match=yes */
static int
sh_reprint_child(const char *out)
{
   const char *p = out;
   int matched = 0;
   while (p != NULL && *p) {
      const char *nl = strchr(p, '\n');
      size_t n = nl ? (size_t)(nl - p) : strlen(p);
      if (n > 0 && p[n - 1] == '\r')
         n--;
      if (n > 0) {
         printf("    child: %.*s\n", (int)n, p);
         if (strncmp(p, "SHARECHILD match=yes", 20) == 0)
            matched = 1;
      }
      p = nl ? nl + 1 : NULL;
   }
   return matched;
}

/* -sharechild（内部参数，由 -share 父进程起）：按共享句柄打开父进程的 D3D9Ex 纹理并逐像素读回比对 */
static void
run_sharechild(IDirect3D9Ex *d9, HANDLE hshare)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DTexture9 *tex = NULL;
   IDirect3DSurface9 *surf = NULL;
   HANDLE href = hshare;
   HRESULT hr = E_FAIL, last = E_FAIL;
   char why[256];
   int ok = 0;

   g_step = "sharechild";
   printf("SHARECHILD open handle=0x%llx width=%u height=%u\n", (unsigned long long)(uintptr_t)hshare,
          SH_TEX_W, SH_TEX_H);
   w = make_focus_window(); /* 隐藏：子进程不出可见画面 */
   if (!w) {
      printf("SHARECHILD window failed gle=%lu\n", (unsigned long)GetLastError());
   } else {
      D3DPRESENT_PARAMETERS pp;
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      pp.SwapEffect = D3DSWAPEFFECT_COPY;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_UNKNOWN;
      pp.hDeviceWindow = w;
      hr = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL,
                                      &dev);
      printf("SHARECHILD CreateDeviceEx(HAL) hr=0x%08lx dev=%p\n", (unsigned long)hr, (void *)dev);
   }
   if (dev) {
      hr = dev->lpVtbl->CreateTexture(dev, SH_TEX_W, SH_TEX_H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                      D3DPOOL_DEFAULT, &tex, &href);
      printf("SHARECHILD CreateTexture(open) hr=0x%08lx tex=%p\n", (unsigned long)hr, (void *)tex);
      if (SUCCEEDED(hr) && tex) {
         hr = tex->lpVtbl->GetSurfaceLevel(tex, 0, &surf);
         if (SUCCEEDED(hr) && surf)
            ok = sh_read_quad(dev, surf, why, sizeof(why), &last);
         else
            snprintf(why, sizeof(why), "GetSurfaceLevel hr=0x%08lx", (unsigned long)hr);
      } else {
         snprintf(why, sizeof(why), "CreateTexture hr=0x%08lx", (unsigned long)hr);
      }
   } else {
      snprintf(why, sizeof(why), "device not created");
   }
   printf("SHARECHILD match=%s %s\n", ok ? "yes" : "no", why);
   test_result(ok, "sharechild");
   list_modules();
   if (surf)
      surf->lpVtbl->Release(surf);
   if (tex)
      tex->lpVtbl->Release(tex);
   if (dev)
      dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -share 的 FP16 与 sRGB 五项：像素格式描述与带格式参数的辅助函数 -------------------------- */

/* 一种像素格式的描述：DXGI 值（建纹理用）、D3D9 打开时给的格式、每像素字节数、格式名，以及四个
   象限的像素字节（内存序原样）。图样按字节原样写进纹理、原样读回比对，不经 Clear 与着色器：
   驱动的换算一旦参与，逐字节相同就说明跨 API 的两侧读的是同一块内存。 */
typedef struct sh_pix_fmt {
   unsigned dxgi;
   D3DFORMAT d3d9;
   unsigned bpp;
   const char *name;
   unsigned char quad[4][8];
} sh_pix_fmt;

/* 16 位浮点四通道：右下象限的 R 是 2.0（half 0x4000），读回逐字节相同就说明没有按 UNORM 量化 */
static const sh_pix_fmt g_sh_fmt_f16 = {
   DXGI_FORMAT_R16G16B16A16_FLOAT, D3DFMT_A16B16G16R16F, 8, "R16G16B16A16_FLOAT",
   {
      { 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3C, 0x00 },
      { 0x00, 0x36, 0x00, 0x2C, 0x80, 0x3B, 0x00, 0x3C },
      { 0x00, 0x2C, 0x80, 0x39, 0x00, 0x32, 0x00, 0x3C },
      { 0x00, 0x40, 0x00, 0x35, 0x00, 0x00, 0x00, 0x3C },
   },
};

/* 8 位 sRGB 四通道（内存序 R,G,B,A）：与 g_sh_quad 同一组颜色，换成 R 在前 */
static const sh_pix_fmt g_sh_fmt_srgb = {
   DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, D3DFMT_A8B8G8R8, 4, "R8G8B8A8_UNORM_SRGB",
   {
      { 0x00, 0x00, 0x00, 0xFF },
      { 0x60, 0x10, 0xF0, 0xFF },
      { 0x10, 0xB0, 0x30, 0xFF },
      { 0xE0, 0x50, 0x00, 0xFF },
   },
};

/* sRGB 采样读回时不判的像素：象限交界在 32，点采样的取整会把交界一侧的纹素带到另一侧，
   两侧各让 2 像素 */
#define SH_SRGB_BAND0 30u
#define SH_SRGB_BAND1 33u

/* 把 n 个字节按内存序拼成十六进制串（why 行里打实际值与期望值用；n 至多 8） */
static void
sh_hex_bytes(char *out, size_t outsz, const unsigned char *p, unsigned n)
{
   unsigned i;
   out[0] = 0;
   for (i = 0; i < n && (size_t)i * 2 + 2 <= outsz; i++)
      snprintf(out + (size_t)i * 2, outsz - (size_t)i * 2, "%02x", p[i]);
}

/* 逐像素按格式描述比对（容差 0）：每个象限的像素字节必须与图样逐字节相同 */
static int
sh_compare_quad_fmt(const unsigned char *img, unsigned pitch, unsigned w, unsigned h, const sh_pix_fmt *fd,
                    char *why, size_t whysz)
{
   unsigned x, y, k;
   why[0] = 0;
   for (y = 0; y < h; y++) {
      const unsigned char *row = img + (size_t)y * pitch;
      for (x = 0; x < w; x++) {
         const unsigned char *want = fd->quad[(x >= w / 2 ? 1u : 0u) + (y >= h / 2 ? 2u : 0u)];
         const unsigned char *got = row + (size_t)x * fd->bpp;
         int bad = 0;
         for (k = 0; k < fd->bpp; k++)
            if (got[k] != want[k])
               bad = 1;
         if (bad) {
            char goth[17], wanth[17];
            sh_hex_bytes(goth, sizeof(goth), got, fd->bpp);
            sh_hex_bytes(wanth, sizeof(wanth), want, fd->bpp);
            snprintf(why, whysz, "first_bad=(%u,%u) got=%s want=%s", x, y, goth, wanth);
            return 0;
         }
      }
   }
   return 1;
}

/* D3D11 侧按格式描述填四象限：32x32 同格式纯色纹理（init data）逐个 CopySubresourceRegion 进去 */
static int
sh_fill_d3d11_fmt(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const sh_pix_fmt *fd,
                  const char **step, HRESULT *last)
{
   int i;
   for (i = 0; i < 4; i++) {
      unsigned char solid[32 * 32 * 8];
      D3D11_TEXTURE2D_DESC sd;
      D3D11_SUBRESOURCE_DATA id;
      ID3D11Texture2D *one = NULL;
      HRESULT hr;
      int p;
      for (p = 0; p < 32 * 32; p++)
         memcpy(solid + (size_t)fd->bpp * (size_t)p, fd->quad[i], fd->bpp);
      memset(&sd, 0, sizeof(sd));
      sd.Width = 32;
      sd.Height = 32;
      sd.MipLevels = 1;
      sd.ArraySize = 1;
      sd.Format = (DXGI_FORMAT)fd->dxgi;
      sd.SampleDesc.Count = 1;
      sd.Usage = D3D11_USAGE_DEFAULT;
      memset(&id, 0, sizeof(id));
      id.pSysMem = solid;
      id.SysMemPitch = 32 * fd->bpp;
      *step = "create_solid";
      hr = dev->lpVtbl->CreateTexture2D(dev, &sd, &id, &one);
      if (FAILED(hr) || !one) {
         *last = hr;
         return 0;
      }
      *step = "copy_subresource";
      ctx->lpVtbl->CopySubresourceRegion(ctx, (ID3D11Resource *)tex, 0, (i & 1) ? 32 : 0, (i & 2) ? 32 : 0, 0,
                                         (ID3D11Resource *)one, 0, NULL);
      one->lpVtbl->Release(one);
   }
   *step = "fill_done";
   *last = S_OK;
   return 1;
}

/* D3D11 侧读回：拷到 STAGING、Map、按格式描述逐字节比对 */
static int
sh_read_d3d11_fmt(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, const sh_pix_fmt *fd,
                  char *why, size_t whysz, HRESULT *last)
{
   D3D11_TEXTURE2D_DESC d, sd;
   ID3D11Texture2D *st = NULL;
   D3D11_MAPPED_SUBRESOURCE mr;
   HRESULT hr;
   int ok = 0;
   memset(&d, 0, sizeof(d));
   tex->lpVtbl->GetDesc(tex, &d);
   sd = d;
   sd.Usage = D3D11_USAGE_STAGING;
   sd.BindFlags = 0;
   sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   sd.MiscFlags = 0;
   hr = dev->lpVtbl->CreateTexture2D(dev, &sd, NULL, &st);
   if (FAILED(hr) || !st) {
      snprintf(why, whysz, "staging CreateTexture2D hr=0x%08lx", (unsigned long)hr);
      *last = hr;
      return 0;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)st, (ID3D11Resource *)tex);
   memset(&mr, 0, sizeof(mr));
   hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &mr);
   if (SUCCEEDED(hr)) {
      ok = sh_compare_quad_fmt((const unsigned char *)mr.pData, mr.RowPitch, d.Width, d.Height, fd, why, whysz);
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st, 0);
   } else {
      snprintf(why, whysz, "staging Map hr=0x%08lx", (unsigned long)hr);
   }
   *last = hr;
   st->lpVtbl->Release(st);
   return ok;
}

/* D3D9 侧读回：GetRenderTargetData 拷到同格式 SYSTEMMEM 表面，LockRect 后逐字节比对 */
static int
sh_read_d3d9_fmt(IDirect3DDevice9Ex *dev, IDirect3DSurface9 *surf, const sh_pix_fmt *fd, char *why,
                 size_t whysz, HRESULT *last)
{
   D3DSURFACE_DESC d;
   IDirect3DSurface9 *mem = NULL;
   HRESULT h1, h2, h3;
   int ok = 0;
   memset(&d, 0, sizeof(d));
   *last = E_FAIL;
   h1 = surf ? surf->lpVtbl->GetDesc(surf, &d) : E_POINTER;
   h2 = SUCCEEDED(h1) ? dev->lpVtbl->CreateOffscreenPlainSurface(dev, d.Width, d.Height, d.Format,
                                                                D3DPOOL_SYSTEMMEM, &mem, NULL)
                      : h1;
   h3 = SUCCEEDED(h2) ? dev->lpVtbl->GetRenderTargetData(dev, surf, mem) : h2;
   *last = h3;
   if (SUCCEEDED(h3)) {
      if (d.Format != fd->d3d9) {
         snprintf(why, whysz, "format=0x%08lx is not 0x%08lx", (unsigned long)d.Format, (unsigned long)fd->d3d9);
      } else {
         D3DLOCKED_RECT lr;
         HRESULT h4 = mem->lpVtbl->LockRect(mem, &lr, NULL, D3DLOCK_READONLY);
         *last = h4;
         if (SUCCEEDED(h4)) {
            ok = sh_compare_quad_fmt((const unsigned char *)lr.pBits, (unsigned)lr.Pitch, d.Width, d.Height, fd,
                                     why, whysz);
            mem->lpVtbl->UnlockRect(mem);
         } else {
            snprintf(why, whysz, "LockRect hr=0x%08lx", (unsigned long)h4);
         }
      }
   } else {
      snprintf(why, whysz, "GetRenderTargetData hr=0x%08lx", (unsigned long)h3);
   }
   if (mem)
      mem->lpVtbl->Release(mem);
   return ok;
}

/* D3D9 侧按格式描述填四象限：系统内存离屏表面逐象限 LockRect 写入，UpdateSurface 拷进纹理第 0 级。
   不经 Clear（清除色的浮点换算会参与），也不经着色器。 */
static int
sh_fill_d3d9_fmt(IDirect3DDevice9Ex *dev, IDirect3DTexture9 *tex, const sh_pix_fmt *fd, const char **step,
                 HRESULT *last)
{
   IDirect3DSurface9 *mem = NULL, *dst = NULL;
   D3DLOCKED_RECT lr;
   HRESULT hr;
   unsigned i;

   *step = "create_surface";
   hr = dev->lpVtbl->CreateOffscreenPlainSurface(dev, SH_TEX_W, SH_TEX_H, fd->d3d9, D3DPOOL_SYSTEMMEM, &mem, NULL);
   if (FAILED(hr) || !mem) {
      *last = hr;
      return 0;
   }
   *step = "lock";
   hr = mem->lpVtbl->LockRect(mem, &lr, NULL, 0);
   if (SUCCEEDED(hr)) {
      for (i = 0; i < 4; i++) {
         unsigned x0 = (i & 1) ? SH_TEX_W / 2 : 0, y0 = (i & 2) ? SH_TEX_H / 2 : 0;
         unsigned x, y;
         for (y = 0; y < SH_TEX_H / 2; y++) {
            unsigned char *row = (unsigned char *)lr.pBits + (size_t)(y0 + y) * (size_t)lr.Pitch;
            for (x = 0; x < SH_TEX_W / 2; x++)
               memcpy(row + (size_t)(x0 + x) * fd->bpp, fd->quad[i], fd->bpp);
         }
      }
      hr = mem->lpVtbl->UnlockRect(mem);
   }
   if (SUCCEEDED(hr)) {
      *step = "surface";
      hr = tex->lpVtbl->GetSurfaceLevel(tex, 0, &dst);
   }
   if (SUCCEEDED(hr) && dst) {
      *step = "update";
      hr = dev->lpVtbl->UpdateSurface(dev, mem, NULL, dst, NULL);
   }
   *last = hr;
   if (dst)
      dst->lpVtbl->Release(dst);
   if (mem)
      mem->lpVtbl->Release(mem);
   return SUCCEEDED(hr);
}

/* 把渲染目标换回后备缓冲（-share 的窗口是隐藏焦点窗口，后备缓冲不显示） */
static void
sh_restore_back(IDirect3DDevice9Ex *dev)
{
   IDirect3DSurface9 *back = NULL;
   if (SUCCEEDED(dev->lpVtbl->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) && back) {
      dev->lpVtbl->SetRenderTarget(dev, 0, back);
      back->lpVtbl->Release(back);
   }
}

/* 等 D3D9 设备上已提交的拷贝做完：发一个事件查询并带 D3DGETDATA_FLUSH 轮询到完成。跨 API 之间
   没有隐式同步，D3D11 一侧读 D3D9 刚写过的共享纹理之前要等这一步（不等会读到旧内容）。 */
static int
sh_d3d9_wait(IDirect3DDevice9Ex *dev, HRESULT *last)
{
   IDirect3DQuery9 *q = NULL;
   HRESULT hr;
   int ok;
   hr = dev->lpVtbl->CreateQuery(dev, D3DQUERYTYPE_EVENT, &q);
   if (FAILED(hr) || !q) {
      *last = hr;
      return 0;
   }
   hr = q->lpVtbl->Issue(q, D3DISSUE_END);
   if (FAILED(hr)) {
      *last = hr;
      q->lpVtbl->Release(q);
      return 0;
   }
   ok = q_poll(q, NULL, 0, NULL, last);
   q->lpVtbl->Release(q);
   return ok;
}

/* 经 D3D11 或 D3D11On12 建 MISC_SHARED 的渲染目标纹理、按格式填四象限、等 GPU 完成、取旧式句柄。
   tag 是填充与等待行的前缀（d3d12 / d3d11），devname 是建纹理那一行的设备名。回 1 = 全部成功；
   失败时 step 与 last 写走到哪一步。 */
static int
sh_shared_texture(ID3D11Device *d11, ID3D11DeviceContext *c11, const sh_pix_fmt *fd, const char *tag,
                  const char *devname, ID3D11Texture2D **tex, HANDLE *handle, const char **step, HRESULT *last)
{
   D3D11_TEXTURE2D_DESC td;
   IDXGIResource *res = NULL;
   HRESULT hr;

   *tex = NULL;
   *handle = NULL;
   memset(&td, 0, sizeof(td));
   td.Width = SH_TEX_W;
   td.Height = SH_TEX_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = (DXGI_FORMAT)fd->dxgi;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
   *step = "create";
   hr = d11->lpVtbl->CreateTexture2D(d11, &td, NULL, tex);
   printf("  share: %s CreateTexture2D(MISC_SHARED %s) hr=0x%08lx tex=%p\n", devname, fd->name, (unsigned long)hr,
          (void *)*tex);
   if (FAILED(hr) || !*tex) {
      *last = hr;
      return 0;
   }
   if (!sh_fill_d3d11_fmt(d11, c11, *tex, fd, step, last)) {
      printf("  share: %s fill step=%s hr=0x%08lx\n", tag, *step, (unsigned long)*last);
      return 0;
   }
   printf("  share: %s fill step=ok hr=0x00000000\n", tag);
   if (!sh_d3d11_wait(d11, c11, last)) {
      printf("  share: %s wait incomplete hr=0x%08lx\n", tag, (unsigned long)*last);
      *step = "wait";
      return 0;
   }
   printf("  share: %s wait complete hr=0x00000000\n", tag);
   *step = "handle";
   hr = (*tex)->lpVtbl->QueryInterface(*tex, &IID_IDXGIResource, (void **)&res);
   if (SUCCEEDED(hr) && res) {
      hr = res->lpVtbl->GetSharedHandle(res, handle);
      printf("  share: %s GetSharedHandle hr=0x%08lx handle=0x%llx\n", devname, (unsigned long)hr,
             (unsigned long long)(uintptr_t)*handle);
      res->lpVtbl->Release(res);
   } else {
      printf("  share: QueryInterface(IDXGIResource) hr=0x%08lx\n", (unsigned long)hr);
   }
   *last = hr;
   if (FAILED(hr) || !*handle) {
      *handle = NULL;
      return 0;
   }
   return 1;
}

/* D3D9Ex 按格式描述打开共享句柄、取第 0 级表面并逐字节读回。fmt_check 是 CheckDeviceFormat 的结果：
   不过时仍打开一次（记录运行时对这类句柄回什么），由调用方记 SKIP。打开的行、记录行与读回的行
   都打在这里；tex_out 与 surf_out 由调用方释放。回 1 = 读回与图样逐字节相同。 */
static int
sh_d9_open_read(IDirect3DDevice9Ex *dev, HANDLE h, const sh_pix_fmt *fd, const char *item, HRESULT fmt_check,
                IDirect3DTexture9 **tex_out, IDirect3DSurface9 **surf_out, HRESULT *hr_open, char *why,
                size_t whysz, HRESULT *last)
{
   HANDLE href = h;
   IDirect3DTexture9 *tex = NULL;
   IDirect3DSurface9 *surf = NULL;
   HRESULT hr;
   int ok = 0;

   *tex_out = NULL;
   *surf_out = NULL;
   hr = dev->lpVtbl->CreateTexture(dev, SH_TEX_W, SH_TEX_H, 1, D3DUSAGE_RENDERTARGET, fd->d3d9, D3DPOOL_DEFAULT,
                                   &tex, &href);
   *hr_open = hr;
   printf("  share: D3D9 CreateTexture(open %s handle 0x%llx fmt=%u) hr=0x%08lx tex=%p\n", item,
          (unsigned long long)(uintptr_t)h, (unsigned)fd->d3d9, (unsigned long)hr, (void *)tex);
   if (FAILED(fmt_check))
      printf("  share: record %s d3d9-format-not-supported fmt=%u check hr=0x%08lx open hr=0x%08lx\n", item,
             (unsigned)fd->d3d9, (unsigned long)fmt_check, (unsigned long)hr);
   if (SUCCEEDED(hr) && tex) {
      hr = tex->lpVtbl->GetSurfaceLevel(tex, 0, &surf);
      if (SUCCEEDED(hr) && surf)
         ok = sh_read_d3d9_fmt(dev, surf, fd, why, whysz, last);
      else
         snprintf(why, whysz, "GetSurfaceLevel hr=0x%08lx", (unsigned long)hr);
   } else {
      snprintf(why, whysz, "D3D9 CreateTexture(open) hr=0x%08lx", (unsigned long)hr);
   }
   if (SUCCEEDED(fmt_check))
      printf("  share: D3D9 read of the %s shared texture %s %s\n", item, ok ? "match" : "mismatch",
             ok ? "" : why);
   *tex_out = tex;
   *surf_out = surf;
   return ok;
}

/* sRGB 采样读回：按象限的 [下限, 上限] 逐像素比对，跳过象限交界两侧各 2 像素 */
static int
sh_srgb_compare(const unsigned char *img, unsigned pitch, unsigned w, unsigned h, const unsigned char lo[4][4],
                const unsigned char hi[4][4], char *why, size_t whysz)
{
   unsigned x, y, k;
   why[0] = 0;
   for (y = 0; y < h; y++) {
      const unsigned char *row = img + (size_t)y * pitch;
      if (y >= SH_SRGB_BAND0 && y <= SH_SRGB_BAND1)
         continue;
      for (x = 0; x < w; x++) {
         unsigned q;
         const unsigned char *got;
         int bad = 0;
         if (x >= SH_SRGB_BAND0 && x <= SH_SRGB_BAND1)
            continue;
         q = (x >= w / 2 ? 1u : 0u) + (y >= h / 2 ? 2u : 0u);
         got = row + (size_t)x * 4;
         for (k = 0; k < 4; k++)
            if (got[k] < lo[q][k] || got[k] > hi[q][k])
               bad = 1;
         if (bad) {
            /* got 按内存序拼成 0xAARRGGBB 打印；want 按通道打印区间 */
            snprintf(why, whysz,
                     "first_bad=(%u,%u) got=%02x%02x%02x%02x want=R[%u,%u] G[%u,%u] B[%u,%u] A=%u", x, y, got[3],
                     got[2], got[1], got[0], lo[q][2], hi[q][2], lo[q][1], hi[q][1], lo[q][0], hi[q][0], lo[q][3]);
            return 0;
         }
      }
   }
   return 1;
}

/* sRGB 采样：把打开的 sRGB 纹理以 SRGBTEXTURE 采样画满一张 64x64 A8R8G8B8 渲染目标，读回后按
   D3D11 功能规范 3.2.3.7 的容差区间比对（象限交界两侧各 2 像素跳过：点采样的取整会把交界
   一侧的纹素带到另一侧）。回 1 = 全对。 */
static int
sh_srgb_read(IDirect3DDevice9Ex *dev, IDirect3DTexture9 *tex, char *why, size_t whysz, HRESULT *last)
{
   /* 内存序 B,G,R,A；每通道 [下限, 上限] 按 D3D11 功能规范 3.2.3.7 的容差由 8 位量化推出 */
   static const unsigned char lo[4][4] = {
      { 0x00, 0x00, 0x00, 0xFF },
      { 0xDD, 0x01, 0x1D, 0xFF },
      { 0x07, 0x6E, 0x01, 0xFF },
      { 0x00, 0x14, 0xBD, 0xFF },
   };
   static const unsigned char hi[4][4] = {
      { 0x00, 0x00, 0x00, 0xFF },
      { 0xDF, 0x01, 0x1E, 0xFF },
      { 0x08, 0x70, 0x01, 0xFF },
      { 0x00, 0x15, 0xBF, 0xFF },
   };
   struct sv {
      float x, y, z, rhw, u, v;
   };
   IDirect3DSurface9 *rt = NULL, *mem = NULL;
   D3DVIEWPORT9 vp;
   D3DSURFACE_DESC sd;
   struct sv q[4];
   const char *step = "create_rt";
   HRESULT hr;
   int ok = 0, i;

   why[0] = 0;
   for (i = 0; i < 4; i++) {
      q[i].x = (i & 1) ? (float)SH_TEX_W - 0.5f : -0.5f;
      q[i].y = (i & 2) ? (float)SH_TEX_H - 0.5f : -0.5f;
      q[i].z = 0.5f;
      q[i].rhw = 1.0f;
      q[i].u = (i & 1) ? 1.0f : 0.0f;
      q[i].v = (i & 2) ? 1.0f : 0.0f;
   }
   hr = dev->lpVtbl->CreateRenderTarget(dev, SH_TEX_W, SH_TEX_H, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE,
                                        &rt, NULL);
   if (SUCCEEDED(hr) && rt) {
      /* 视口按渲染目标给：设备建在隐藏焦点窗口上，后备缓冲比 64x64 小，缺省视口会裁掉一部分 */
      memset(&vp, 0, sizeof(vp));
      vp.Width = SH_TEX_W;
      vp.Height = SH_TEX_H;
      vp.MaxZ = 1.0f;
      step = "viewport";
      hr = dev->lpVtbl->SetViewport(dev, &vp);
   }
   if (SUCCEEDED(hr)) {
      step = "reset";
      hr = st_reset_states(dev);
   }
   if (SUCCEEDED(hr)) {
      step = "rt";
      hr = dev->lpVtbl->SetRenderTarget(dev, 0, rt);
   }
   if (SUCCEEDED(hr)) {
      step = "srgbtex";
      hr = dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_SRGBTEXTURE, TRUE);
   }
   if (SUCCEEDED(hr)) {
      step = "op";
      hr = dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
   }
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
   if (SUCCEEDED(hr)) {
      step = "tex";
      hr = dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)tex);
   }
   if (SUCCEEDED(hr)) {
      step = "fvf";
      hr = dev->lpVtbl->SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_TEX1);
   }
   if (SUCCEEDED(hr)) {
      step = "begin";
      hr = dev->lpVtbl->BeginScene(dev);
   }
   if (SUCCEEDED(hr)) {
      step = "draw";
      hr = dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(q[0]));
   }
   if (SUCCEEDED(hr)) {
      step = "end";
      hr = dev->lpVtbl->EndScene(dev);
   }
   if (SUCCEEDED(hr)) {
      step = "desc";
      memset(&sd, 0, sizeof(sd));
      hr = rt->lpVtbl->GetDesc(rt, &sd);
   }
   if (SUCCEEDED(hr)) {
      step = "mem";
      hr = dev->lpVtbl->CreateOffscreenPlainSurface(dev, sd.Width, sd.Height, sd.Format, D3DPOOL_SYSTEMMEM, &mem,
                                                    NULL);
   }
   if (SUCCEEDED(hr)) {
      step = "read";
      hr = dev->lpVtbl->GetRenderTargetData(dev, rt, mem);
   }
   if (SUCCEEDED(hr)) {
      D3DLOCKED_RECT lr;
      step = "lock";
      hr = mem->lpVtbl->LockRect(mem, &lr, NULL, D3DLOCK_READONLY);
      if (SUCCEEDED(hr)) {
         ok = sh_srgb_compare((const unsigned char *)lr.pBits, (unsigned)lr.Pitch, sd.Width, sd.Height, lo, hi, why,
                              whysz);
         mem->lpVtbl->UnlockRect(mem);
      }
   }
   *last = hr;
   if (!ok && why[0] == 0)
      snprintf(why, whysz, "step=%s hr=0x%08lx", step, (unsigned long)hr);
   /* 收尾：渲染目标换回后备缓冲、解绑纹理、sRGB 采样状态复位 */
   sh_restore_back(dev);
   dev->lpVtbl->SetTexture(dev, 0, NULL);
   dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_SRGBTEXTURE, FALSE);
   if (mem)
      mem->lpVtbl->Release(mem);
   if (rt)
      rt->lpVtbl->Release(rt);
   return ok;
}

/* sRGB 写出：把打开的 sRGB 纹理当渲染目标、SRGBWRITEENABLE=TRUE，画满漫反射色
   D3DCOLOR 0xFF4080C0。按 D3D11 功能规范 3.2.3.8 的换算，读回内存序 R,G,B,A 是 137,188,225,255
   （整数一侧 0.6 ULP 在本例不改变取整结果，区间宽 0）。回 1 = 全对。 */
static int
sh_srgb_write(IDirect3DDevice9Ex *dev, IDirect3DTexture9 *tex, char *why, size_t whysz, HRESULT *last)
{
   static const unsigned char want[4] = { 137, 188, 225, 255 }; /* 内存序 R,G,B,A */
   struct sv {
      float x, y, z, rhw;
      DWORD color;
   };
   IDirect3DSurface9 *rt = NULL, *mem = NULL;
   D3DVIEWPORT9 vp;
   D3DSURFACE_DESC sd;
   struct sv q[4];
   const char *step = "surface";
   HRESULT hr;
   int ok = 0, i;

   why[0] = 0;
   for (i = 0; i < 4; i++) {
      q[i].x = (i & 1) ? (float)SH_TEX_W - 0.5f : -0.5f;
      q[i].y = (i & 2) ? (float)SH_TEX_H - 0.5f : -0.5f;
      q[i].z = 0.5f;
      q[i].rhw = 1.0f;
      q[i].color = D3DCOLOR_ARGB(0xFF, 0x40, 0x80, 0xC0);
   }
   hr = tex->lpVtbl->GetSurfaceLevel(tex, 0, &rt);
   if (SUCCEEDED(hr) && rt) {
      memset(&vp, 0, sizeof(vp));
      vp.Width = SH_TEX_W;
      vp.Height = SH_TEX_H;
      vp.MaxZ = 1.0f;
      step = "viewport";
      hr = dev->lpVtbl->SetViewport(dev, &vp);
   }
   if (SUCCEEDED(hr)) {
      step = "reset";
      hr = st_reset_states(dev);
   }
   if (SUCCEEDED(hr)) {
      step = "rt";
      hr = dev->lpVtbl->SetRenderTarget(dev, 0, rt);
   }
   if (SUCCEEDED(hr)) {
      step = "srgbwrite";
      hr = dev->lpVtbl->SetRenderState(dev, D3DRS_SRGBWRITEENABLE, TRUE);
   }
   if (SUCCEEDED(hr)) {
      step = "fvf";
      hr = dev->lpVtbl->SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
   }
   if (SUCCEEDED(hr)) {
      step = "op";
      hr = dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
   }
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE);
   if (SUCCEEDED(hr)) {
      step = "begin";
      hr = dev->lpVtbl->BeginScene(dev);
   }
   if (SUCCEEDED(hr)) {
      step = "draw";
      hr = dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, q, sizeof(q[0]));
   }
   if (SUCCEEDED(hr)) {
      step = "end";
      hr = dev->lpVtbl->EndScene(dev);
   }
   if (SUCCEEDED(hr)) {
      step = "desc";
      memset(&sd, 0, sizeof(sd));
      hr = rt->lpVtbl->GetDesc(rt, &sd);
   }
   if (SUCCEEDED(hr)) {
      step = "mem";
      hr = dev->lpVtbl->CreateOffscreenPlainSurface(dev, sd.Width, sd.Height, sd.Format, D3DPOOL_SYSTEMMEM, &mem,
                                                    NULL);
   }
   if (SUCCEEDED(hr)) {
      step = "read";
      hr = dev->lpVtbl->GetRenderTargetData(dev, rt, mem);
   }
   if (SUCCEEDED(hr)) {
      D3DLOCKED_RECT lr;
      step = "lock";
      hr = mem->lpVtbl->LockRect(mem, &lr, NULL, D3DLOCK_READONLY);
      if (SUCCEEDED(hr)) {
         unsigned x, y;
         ok = 1;
         for (y = 0; y < sd.Height && ok; y++) {
            const unsigned char *row = (const unsigned char *)lr.pBits + (size_t)y * (size_t)lr.Pitch;
            for (x = 0; x < sd.Width && ok; x++) {
               const unsigned char *got = row + (size_t)x * 4;
               if (memcmp(got, want, 4) != 0) {
                  ok = 0;
                  snprintf(why, whysz, "first_bad=(%u,%u) got=%02x%02x%02x%02x want=%02x%02x%02x%02x", x, y,
                           got[3], got[2], got[1], got[0], want[3], want[2], want[1], want[0]);
               }
            }
         }
         mem->lpVtbl->UnlockRect(mem);
      }
   }
   *last = hr;
   if (!ok && why[0] == 0)
      snprintf(why, whysz, "step=%s hr=0x%08lx", step, (unsigned long)hr);
   sh_restore_back(dev);
   dev->lpVtbl->SetRenderState(dev, D3DRS_SRGBWRITEENABLE, FALSE);
   if (mem)
      mem->lpVtbl->Release(mem);
   if (rt)
      rt->lpVtbl->Release(rt);
   return ok;
}

/* 两条记录行（不判）：同一台 D3D11On12 设备再建 B8G8R8A8_UNORM_SRGB 与 B8G8R8X8_UNORM_SRGB 两张
   共享纹理，交 D3D9 以 A8R8G8B8、X8R8G8B8 打开。D3D9 运行时只放行 DXGI 10、24、28、29、87、88
   六种句柄，91、93 在调驱动之前就被拒；记录的是运行时回什么。 */
static void
sh_srgb_records(IDirect3DDevice9Ex *dev, ID3D11Device *d11)
{
   static const unsigned dxgi[2] = { DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8X8_UNORM_SRGB };
   static const D3DFORMAT fmt9[2] = { D3DFMT_A8R8G8B8, D3DFMT_X8R8G8B8 };
   int i;
   for (i = 0; i < 2; i++) {
      D3D11_TEXTURE2D_DESC td;
      ID3D11Texture2D *t11 = NULL;
      IDXGIResource *res = NULL;
      IDirect3DTexture9 *t9 = NULL;
      HANDLE h = NULL;
      HRESULT hr, hr_rec;
      memset(&td, 0, sizeof(td));
      td.Width = SH_TEX_W;
      td.Height = SH_TEX_H;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = (DXGI_FORMAT)dxgi[i];
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
      td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
      hr = d11->lpVtbl->CreateTexture2D(d11, &td, NULL, &t11);
      if (SUCCEEDED(hr) && t11) {
         hr = t11->lpVtbl->QueryInterface(t11, &IID_IDXGIResource, (void **)&res);
         if (SUCCEEDED(hr) && res) {
            hr = res->lpVtbl->GetSharedHandle(res, &h);
            res->lpVtbl->Release(res);
         }
      }
      hr_rec = hr;
      if (SUCCEEDED(hr) && h) {
         HANDLE href = h;
         hr_rec = dev->lpVtbl->CreateTexture(dev, SH_TEX_W, SH_TEX_H, 1, D3DUSAGE_RENDERTARGET, fmt9[i],
                                             D3DPOOL_DEFAULT, &t9, &href);
      }
      printf("  share: record sh_d12_srgb dxgi=%u open hr=0x%08lx (the D3D9 runtime passes only DXGI 10, 24, 28, "
             "29, 87, 88)\n", dxgi[i], (unsigned long)hr_rec);
      if (t9)
         t9->lpVtbl->Release(t9);
      if (t11)
         t11->lpVtbl->Release(t11);
   }
}

/* 一项"别的 API 建、D3D9 打开"的判据：建共享纹理、等 GPU 完成、取旧式句柄、内核侧记录、D3D9
   打开并逐字节读回。srgb_steps 非 0 时另做采样与写出两步，三步都过才 PASS。
   item 是项名（也用作读回行的主体与判据名），tag 是填充与等待行的前缀（d3d12 / d3d11），
   devname 是建纹理那一行的设备名（D3D11On12 / D3D11），kmt_tag 是内核侧记录的标签。 */
static void
sh_other_api_item(IDirect3D9Ex *d9, IDirect3DDevice9Ex *dev, ID3D11Device *d11, ID3D11DeviceContext *c11,
                  const sh_pix_fmt *fd, const LUID *luid, const char *item, const char *tag, const char *devname,
                  const char *kmt_tag, int srgb_steps)
{
   ID3D11Texture2D *t11 = NULL;
   IDirect3DTexture9 *t9 = NULL;
   IDirect3DSurface9 *s9 = NULL;
   HANDLE h = NULL;
   char why[256];
   const char *step = "create";
   HRESULT last = E_FAIL, fmt_check, hr_open = E_FAIL;
   int ok = 0, srgb_ok = 1;

   why[0] = 0;
   if (!sh_shared_texture(d11, c11, fd, tag, devname, &t11, &h, &step, &last)) {
      snprintf(why, sizeof(why), "texture step=%s hr=0x%08lx", step, (unsigned long)last);
      printf("  share: %s texture failed %s\n", item, why);
      test_result(0, item);
      goto out;
   }
   sh_kmt_dump(kmt_tag, luid, h, 1, NULL, 0);
   fmt_check = d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                             D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE, fd->d3d9);
   ok = sh_d9_open_read(dev, h, fd, item, fmt_check, &t9, &s9, &hr_open, why, sizeof(why), &last);
   if (FAILED(fmt_check)) {
      printf("  share: SKIP %s reason=d3d9-format-not-supported fmt=%u hr=0x%08lx\n", item, (unsigned)fd->d3d9,
             (unsigned long)fmt_check);
      test_skip(item);
      goto out;
   }
   if (ok && srgb_steps) {
      HRESULT hsr = d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                  D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_SRGBREAD,
                                                  D3DRTYPE_TEXTURE, fd->d3d9);
      HRESULT hsw = d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                                  D3DUSAGE_RENDERTARGET | D3DUSAGE_QUERY_SRGBWRITE,
                                                  D3DRTYPE_TEXTURE, fd->d3d9);
      int r, w;
      if (FAILED(hsr)) {
         printf("  share: %s srgb-read skipped reason=d3d9-format-not-supported fmt=%u hr=0x%08lx\n", item,
                (unsigned)fd->d3d9, (unsigned long)hsr);
         srgb_ok = 0;
      } else {
         r = sh_srgb_read(dev, t9, why, sizeof(why), &last);
         printf("  share: %s srgb-read %s %s\n", item, r ? "match" : "mismatch", r ? "" : why);
         if (!r)
            srgb_ok = 0;
      }
      if (FAILED(hsw)) {
         printf("  share: %s srgb-write skipped reason=d3d9-format-not-supported fmt=%u hr=0x%08lx\n", item,
                (unsigned)fd->d3d9, (unsigned long)hsw);
         srgb_ok = 0;
      } else {
         w = sh_srgb_write(dev, t9, why, sizeof(why), &last);
         printf("  share: %s srgb-write %s %s\n", item, w ? "match" : "mismatch", w ? "" : why);
         if (!w)
            srgb_ok = 0;
      }
      ok = ok && srgb_ok;
   }
   if (!ok && g_9on12 && hr_open == (HRESULT)0x80070057) {
      printf("  share: SKIP %s reason=d3d9on12-shared-handle-not-d3dkmt hr=0x%08lx "
             "(the D3D9 runtime rejected the handle before calling the driver)\n", item,
             (unsigned long)hr_open);
      test_skip(item);
   } else {
      test_result(ok, item);
   }
out:
   if (s9)
      s9->lpVtbl->Release(s9);
   if (t9)
      t9->lpVtbl->Release(t9);
   if (t11)
      t11->lpVtbl->Release(t11);
}

/* D3D9 自建的共享 FP16 纹理交 D3D11 打开读回。另建一张非共享的同格式渲染目标并随即释放：
   这一行让驱动写出非共享 FP16 渲染目标的 CreateResource 行，板上核对它仍是屏建（这一行不判）。 */
static void
sh_d9_f16_item(IDirect3D9Ex *d9, IDirect3DDevice9Ex *dev, ID3D11Device *d11, ID3D11DeviceContext *c11,
               const LUID *luid)
{
   IDirect3DSurface9 *ns = NULL;
   IDirect3DTexture9 *t9 = NULL;
   ID3D11Texture2D *t11 = NULL;
   HANDLE h = NULL;
   char why[256];
   const char *step = "create_rt";
   HRESULT last = E_FAIL, hr, hr_open = E_FAIL, fmt_check;
   int ok = 0;

   why[0] = 0;
   hr = dev->lpVtbl->CreateRenderTarget(dev, SH_TEX_W, SH_TEX_H, D3DFMT_A16B16G16R16F, D3DMULTISAMPLE_NONE, 0,
                                        FALSE, &ns, NULL);
   printf("  share: nonshared A16B16G16R16F render target hr=0x%08lx\n", (unsigned long)hr);
   if (ns) {
      ns->lpVtbl->Release(ns);
      ns = NULL;
   }

   fmt_check = d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8,
                                             D3DUSAGE_RENDERTARGET, D3DRTYPE_TEXTURE, D3DFMT_A16B16G16R16F);
   step = "create_shared";
   hr = dev->lpVtbl->CreateTexture(dev, SH_TEX_W, SH_TEX_H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A16B16G16R16F,
                                   D3DPOOL_DEFAULT, &t9, &h);
   printf("  share: CreateTexture(shared) %ux%u A16B16G16R16F RENDERTARGET DEFAULT hr=0x%08lx tex=%p "
          "handle=0x%llx\n", SH_TEX_W, SH_TEX_H, (unsigned long)hr, (void *)t9, (unsigned long long)(uintptr_t)h);
   if (SUCCEEDED(hr) && t9 && h) {
      sh_kmt_dump("d3d9-f16-created", luid, h, 1, NULL, 0);
      ok = sh_fill_d3d9_fmt(dev, t9, &g_sh_fmt_f16, &step, &last);
      printf("  share: d3d9 fill step=%s hr=0x%08lx\n", ok ? "ok" : step, (unsigned long)last);
      if (ok) {
         /* 等拷贝做完再让 D3D11 读：两个 API 之间没有隐式同步 */
         ok = sh_d3d9_wait(dev, &last);
         printf("  share: d3d9 wait %s hr=0x%08lx\n", ok ? "complete" : "incomplete", (unsigned long)last);
      }
      if (ok) {
         HANDLE href = h;
         hr_open = d11->lpVtbl->OpenSharedResource(d11, href, &IID_ID3D11Texture2D, (void **)&t11);
         printf("  share: D3D11 OpenSharedResource(0x%llx) hr=0x%08lx tex=%p\n", (unsigned long long)(uintptr_t)h,
                (unsigned long)hr_open, (void *)t11);
         if (SUCCEEDED(hr_open) && t11) {
            D3D11_TEXTURE2D_DESC td;
            memset(&td, 0, sizeof(td));
            t11->lpVtbl->GetDesc(t11, &td);
            printf("  share: d3d11 opened desc %ux%u fmt=%u misc=0x%x bind=0x%x\n", td.Width, td.Height, td.Format,
                   td.MiscFlags, td.BindFlags);
            ok = sh_read_d3d11_fmt(d11, c11, t11, &g_sh_fmt_f16, why, sizeof(why), &last);
            printf("  share: D3D11 read of the D3D9 shared A16B16G16R16F texture %s %s\n", ok ? "match" : "mismatch",
                   ok ? "" : why);
         } else {
            ok = 0;
            snprintf(why, sizeof(why), "OpenSharedResource hr=0x%08lx", (unsigned long)hr_open);
         }
      } else {
         snprintf(why, sizeof(why), "d3d9 fill step=%s hr=0x%08lx", step, (unsigned long)last);
      }
   } else {
      snprintf(why, sizeof(why), "D3D9 CreateTexture(shared) hr=0x%08lx", (unsigned long)hr);
   }
   if (FAILED(fmt_check)) {
      printf("  share: SKIP sh_d9_f16 reason=d3d9-format-not-supported fmt=%u hr=0x%08lx\n",
             (unsigned)D3DFMT_A16B16G16R16F, (unsigned long)fmt_check);
      test_skip("sh_d9_f16");
   } else if (!ok && g_9on12 && hr_open == (HRESULT)0x80070057) {
      printf("  share: SKIP sh_d9_f16 reason=d3d9on12-shared-handle-not-d3dkmt hr=0x%08lx "
             "(D3D11 cannot open a D3D9On12 shared handle)\n", (unsigned long)hr_open);
      test_skip("sh_d9_f16");
   } else {
      test_result(ok, "sh_d9_f16");
   }
   if (t11)
      t11->lpVtbl->Release(t11);
   if (t9)
      t9->lpVtbl->Release(t9);
}

/* 打开不带 RKG_ALLOC_PRIV2 的共享句柄：D3D11 的 WARP 设备建一张 MISC_SHARED 纹理，它的分配由
   d3d10warp 写分配级私有数据，没有本驱动的 RKG_ALLOC_PRIV2。把这个句柄交给本驱动的 D3D9Ex 打开，
   看缺分配级私有数据时怎么处置：打开被拒（打出 hr）或打开成功（驱动按“CPU 映射不了”处理，只在
   D3D10UMD_D3D9_TRACE 的日志里写 basis=no-alloc-priv 一行）。两种处置各自记一行，都不判失败；唯一
   判失败的是打开之后本进程的 D3D9 设备被弄坏——判据取打开之后对本进程那张共享纹理的读回，逐象限仍要
   相同。WARP 设备建不起来（系统没有 d3d10warp）、共享句柄拿不到时记 SKIP；-9on12/-warp 下整条 D3D9
   链也在 WARP 上，这一路回到普通的 WARP 共享，记一行后 SKIP。 */
static void
sh_open_nopriv_item(IDirect3DDevice9Ex *dev, IDirect3DSurface9 *surf, const LUID *luid)
{
   D3D_FEATURE_LEVEL fls[1] = { D3D_FEATURE_LEVEL_10_0 };
   D3D_FEATURE_LEVEL got = D3D_FEATURE_LEVEL_10_0;
   D3D11_TEXTURE2D_DESC td;
   ID3D11Device *d11 = NULL;
   ID3D11DeviceContext *c11 = NULL;
   ID3D11Texture2D *twarp = NULL;
   IDXGIResource *res = NULL;
   IDirect3DTexture9 *tex_open = NULL;
   IDirect3DSurface9 *opened_surf = NULL, *sysmem = NULL;
   HANDLE hwarp = NULL, href;
   char why[256];
   HRESULT hr, opened = E_FAIL, last_rd = E_FAIL;
   int ok;

   why[0] = 0;
   if (!sh_load_d3d11()) {
      printf("  share: SKIP sh_open_nopriv reason=no-d3d11 (LoadLibraryA d3d11.dll gle=%lu)\n",
             (unsigned long)GetLastError());
      test_skip("sh_open_nopriv");
      return;
   }
   /* 不按 D3D9 适配器挑：故意用微软的软件适配器，才拿得到不带本驱动分配级私有数据的分配 */
   hr = g_d3d11_create(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, fls, 1, D3D11_SDK_VERSION, &d11, &got, &c11);
   printf("  share: D3D11CreateDevice(WARP) hr=0x%08lx fl=0x%x dev=%p ctx=%p\n", (unsigned long)hr, (unsigned)got,
          (void *)d11, (void *)c11);
   if (FAILED(hr) || !d11 || !c11) {
      printf("  share: SKIP sh_open_nopriv reason=no-warp-device hr=0x%08lx\n", (unsigned long)hr);
      test_skip("sh_open_nopriv");
      goto done;
   }

   memset(&td, 0, sizeof(td));
   td.Width = SH_TEX_W;
   td.Height = SH_TEX_H;
   td.MipLevels = 1;
   td.ArraySize = 1;
   td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   td.SampleDesc.Count = 1;
   td.Usage = D3D11_USAGE_DEFAULT;
   td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
   td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
   hr = d11->lpVtbl->CreateTexture2D(d11, &td, NULL, &twarp);
   printf("  share: D3D11(WARP) CreateTexture2D(MISC_SHARED B8G8R8A8) hr=0x%08lx tex=%p\n", (unsigned long)hr,
          (void *)twarp);
   if (SUCCEEDED(hr) && twarp) {
      hr = twarp->lpVtbl->QueryInterface(twarp, &IID_IDXGIResource, (void **)&res);
      if (SUCCEEDED(hr) && res) {
         hr = res->lpVtbl->GetSharedHandle(res, &hwarp);
         res->lpVtbl->Release(res);
         res = NULL;
      }
      printf("  share: D3D11(WARP) GetSharedHandle hr=0x%08lx handle=0x%llx\n", (unsigned long)hr,
             (unsigned long long)(uintptr_t)hwarp);
   }
   if (!hwarp) {
      printf("  share: SKIP sh_open_nopriv reason=no-warp-shared-handle hr=0x%08lx\n", (unsigned long)hr);
      test_skip("sh_open_nopriv");
      goto done;
   }

   sh_kmt_dump("warp-created", luid, hwarp, 1, NULL, 0);
   href = hwarp;
   opened = dev->lpVtbl->CreateTexture(dev, SH_TEX_W, SH_TEX_H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                       D3DPOOL_DEFAULT, &tex_open, &href);
   printf("  share: D3D9 CreateTexture(open warp handle 0x%llx) hr=0x%08lx tex=%p\n",
          (unsigned long long)(uintptr_t)hwarp, (unsigned long)opened, (void *)tex_open);
   printf("  share: record sh_open_nopriv verdict=%s hr=0x%08lx\n",
          SUCCEEDED(opened) && tex_open ? "opened" : "rejected", (unsigned long)opened);
   /* 打开成功时的读回只记 hr（这张纹理的内容由 WARP 那边定，不比对）：驱动缺分配级私有数据时按
      “CPU 映射不了”处理，读回经 GPU 拷贝或直接被拒，两种都不判 */
   if (SUCCEEDED(opened) && tex_open) {
      if (SUCCEEDED(tex_open->lpVtbl->GetSurfaceLevel(tex_open, 0, &opened_surf)) && opened_surf &&
          SUCCEEDED(dev->lpVtbl->CreateOffscreenPlainSurface(dev, SH_TEX_W, SH_TEX_H, D3DFMT_A8R8G8B8,
                                                            D3DPOOL_SYSTEMMEM, &sysmem, NULL)) &&
          sysmem) {
         last_rd = dev->lpVtbl->GetRenderTargetData(dev, opened_surf, sysmem);
         printf("  share: read back the opened warp texture hr=0x%08lx\n", (unsigned long)last_rd);
      }
   }

   /* 判据：打开之后本进程那张共享纹理逐象限仍读得回来（设备没被弄坏） */
   ok = sh_read_quad(dev, surf, why, sizeof(why), &last_rd);
   printf("  share: self readback after the no-priv open %s %s\n", ok ? "match" : "mismatch", ok ? "" : why);
   if (g_9on12 || g_warp) {
      printf("  share: SKIP sh_open_nopriv reason=warp-on-both-sides\n");
      test_skip("sh_open_nopriv");
   } else {
      test_result(ok, "sh_open_nopriv");
   }

done:
   if (sysmem)
      sysmem->lpVtbl->Release(sysmem);
   if (opened_surf)
      opened_surf->lpVtbl->Release(opened_surf);
   if (tex_open)
      tex_open->lpVtbl->Release(tex_open);
   if (twarp)
      twarp->lpVtbl->Release(twarp);
   if (c11)
      c11->lpVtbl->Release(c11);
   if (d11)
      d11->lpVtbl->Release(d11);
}

static void
run_share(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DTexture9 *tex = NULL, *tex_open = NULL;
   IDirect3DSurface9 *surf = NULL, *surf_open = NULL;
   IDirect3DSurface9 *back = NULL;
   HANDLE hshare = NULL;
   LUID luid;
   D3DADAPTER_IDENTIFIER9 id9;
   HRESULT hr = E_FAIL, last = E_FAIL;
   char why[256];
   const char *step = "";
   int ok, made = 0;

   why[0] = 0; /* 早退分支没写 why 时，后面的 mismatch 行不会打出栈上残留 */
   memset(&id9, 0, sizeof(id9));

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("sh_window");
      test_skip("sh_create");
      test_skip("sh_self");
      test_skip("sh_child");
      test_skip("sh_d3d11");
      test_skip("sh_d3d9");
      test_skip("sh_d3d12");
      test_skip("sh_d12_f16");
      test_skip("sh_d12_srgb");
      test_skip("sh_d11_f16");
      test_skip("sh_d11_srgb");
      test_skip("sh_d9_f16");
      test_skip("sh_open_nopriv");
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  share: %u adapters, running on adapter %u only\n", n, g_adapter);

   memset(&luid, 0, sizeof(luid));
   hr = d9->lpVtbl->GetAdapterLUID(d9, g_adapter, &luid);
   printf("  share: GetAdapterLUID hr=0x%08lx luid=%08lx:%08lx\n", (unsigned long)hr,
          (unsigned long)luid.HighPart, (unsigned long)luid.LowPart);
   /* D3D11 一侧按这块 GPU 的厂商号、设备号与描述找 DXGI 适配器（sh_pick_adapter） */
   hr = d9->lpVtbl->GetAdapterIdentifier(d9, g_adapter, 0, &id9);
   if (FAILED(hr))
      printf("  share: GetAdapterIdentifier(%u) hr=0x%08lx\n", g_adapter, (unsigned long)hr);

   /* 隐藏焦点窗口：共享相不画任何可见画面（CreateDeviceEx 必须给焦点窗口） */
   g_step = "sh_window";
   w = make_focus_window();
   if (!w) {
      printf("ERROR: CreateWindowExA for the focus window failed gle=%lu\n", (unsigned long)GetLastError());
   } else {
      D3DPRESENT_PARAMETERS pp;
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      pp.SwapEffect = D3DSWAPEFFECT_COPY; /* 与读回用的后备缓冲语义一致 */
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_UNKNOWN;
      pp.hDeviceWindow = w;
      hr = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL,
                                      &dev);
      printf("  adapter[%u]: CreateDeviceEx(HAL, copy, hidden) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr,
             (void *)dev);
   }
   test_hr(SUCCEEDED(hr) && dev, "sh_window", hr);
   if (!dev) {
      test_skip("sh_create");
      test_skip("sh_self");
      test_skip("sh_child");
      test_skip("sh_d3d11");
      test_skip("sh_d3d9");
      test_skip("sh_d3d12");
      test_skip("sh_d12_f16");
      test_skip("sh_d12_srgb");
      test_skip("sh_d11_f16");
      test_skip("sh_d11_srgb");
      test_skip("sh_d9_f16");
      test_skip("sh_open_nopriv");
      if (w)
         DestroyWindow(w);
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 建共享纹理：pSharedHandle 指向 NULL 时创建，返回时填进共享句柄。句柄是旧式全局句柄，
      不是内核句柄，不能 CloseHandle（D3D11 的 GetSharedHandle 同一口径）。 */
   g_step = "sh_create";
   hr = dev->lpVtbl->CreateTexture(dev, SH_TEX_W, SH_TEX_H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                   D3DPOOL_DEFAULT, &tex, &hshare);
   printf("  share: CreateTexture(shared) %ux%u A8R8G8B8 RENDERTARGET DEFAULT hr=0x%08lx tex=%p handle=0x%llx\n",
          SH_TEX_W, SH_TEX_H, (unsigned long)hr, (void *)tex, (unsigned long long)(uintptr_t)hshare);
   if (SUCCEEDED(hr) && tex)
      hr = tex->lpVtbl->GetSurfaceLevel(tex, 0, &surf);
   ok = SUCCEEDED(hr) && tex && surf && hshare != NULL;
   if (!ok)
      printf("  share: sh_create failed reason=tex=%p surf=%p handle=0x%llx hr=0x%08lx\n", (void *)tex,
             (void *)surf, (unsigned long long)(uintptr_t)hshare, (unsigned long)hr);
   test_result(ok, "sh_create");
   if (hshare)
      sh_kmt_dump("d3d9-created", &luid, hshare, 1, NULL, 0); /* 对照行：D3D9 自建的共享纹理，D3D9 子进程打得开 */

   /* 自校验：填四象限、读回逐像素比对。这一步同时把父进程的 GPU 工作等完，之后子进程才打开 */
   g_step = "sh_self";
   if (ok) {
      ok = sh_fill_d3d9(dev, surf, &step, &last);
      printf("  share: fill step=%s hr=0x%08lx\n", ok ? "ok" : step, (unsigned long)last);
      if (ok) {
         ok = sh_read_quad(dev, surf, why, sizeof(why), &last);
         printf("  share: self readback %s %s\n", ok ? "match" : "mismatch", ok ? "" : why);
      }
      test_result(ok, "sh_self");
   } else {
      test_skip("sh_self");
   }

   /* 把渲染目标换回后备缓冲，共享纹理不再绑在 RT0 上 */
   if (SUCCEEDED(dev->lpVtbl->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &back)) && back) {
      dev->lpVtbl->SetRenderTarget(dev, 0, back);
      back->lpVtbl->Release(back);
      back = NULL;
   }

   /* 跨进程：子进程按句柄打开同一张纹理并逐像素读回 */
   g_step = "sh_child";
   if (ok) {
      char args[96];
      char child_out[SH_CHILD_MAX];
      DWORD code = (DWORD)-1, gle = 0;
      int rc;
      const char *mode = g_warp ? "-warp " : (g_9on12 ? "-9on12 " : "");
      snprintf(args, sizeof(args), "%s-sharechild 0x%llx", mode, (unsigned long long)(uintptr_t)hshare);
      printf("  share: spawn d3d9probe %s\n", args);
      rc = sh_spawn_child(args, child_out, sizeof(child_out), &code, &gle);
      if (rc != 0)
         printf("  share: CreateProcess failed gle=%lu\n", (unsigned long)gle);
      ok = rc == 0 && sh_reprint_child(child_out) && code == 0;
      printf("  share: cross-process open of the D3D9Ex texture %s\n", ok ? "match" : "mismatch");
      test_result(ok, "sh_child");
   } else {
      test_skip("sh_child");
   }

   /* D3D11 读 D3D9Ex 的共享纹理（板上本驱动：旧式 KMT 共享句柄；D3D9On12 的句柄 D3D11 打不开） */
   g_step = "sh_d3d11";
   if (hshare) {
      ID3D11Device *d11 = NULL;
      ID3D11DeviceContext *c11 = NULL;
      char dwhy[256];
      ok = 0;
      hr = E_FAIL;
      made = sh_make_d3d11(&id9, &luid, &d11, &c11, dwhy, sizeof(dwhy));
      if (made < 0) {
         snprintf(why, sizeof(why), "d3d11 adapter: %s", dwhy);
         printf("  share: d3d11 adapter for sh_d3d11 not found: %s\n", dwhy);
      } else if (!made) {
         snprintf(why, sizeof(why), "d3d11 device: %s", dwhy);
         printf("  share: d3d11 device for sh_d3d11 failed: %s\n", dwhy);
      } else {
         ID3D11Texture2D *t11 = NULL;
         hr = d11->lpVtbl->OpenSharedResource(d11, (HANDLE)hshare, &IID_ID3D11Texture2D, (void **)&t11);
         printf("  share: D3D11 OpenSharedResource(0x%llx) hr=0x%08lx tex=%p\n",
                (unsigned long long)(uintptr_t)hshare, (unsigned long)hr, (void *)t11);
         if (SUCCEEDED(hr) && t11) {
            D3D11_TEXTURE2D_DESC td;
            memset(&td, 0, sizeof(td));
            t11->lpVtbl->GetDesc(t11, &td);
            printf("  share: d3d11 opened desc %ux%u fmt=%u misc=0x%x bind=0x%x\n", td.Width, td.Height,
                   td.Format, td.MiscFlags, td.BindFlags);
            ok = sh_read_d3d11(d11, c11, t11, why, sizeof(why), &last);
            printf("  share: D3D11 read of the D3D9Ex shared texture %s %s\n", ok ? "match" : "mismatch",
                   ok ? "" : why);
         } else {
            snprintf(why, sizeof(why), "OpenSharedResource hr=0x%08lx", (unsigned long)hr);
         }
         if (t11)
            t11->lpVtbl->Release(t11);
         c11->lpVtbl->Release(c11);
         d11->lpVtbl->Release(d11);
      }
      /* 只有共享句柄不是 D3DKMT 旧式句柄（E_INVALIDARG）才按 D3D9On12 的限制 SKIP；找不到与 D3D9 同一块
         GPU 的 DXGI 适配器也 SKIP（D3D11 换到别的适配器上测不到本驱动）；探针自己的失败（建设备、读回等）
         照常记 FAIL */
      if (made < 0) {
         printf("  share: SKIP sh_d3d11 reason=no-dxgi-adapter-for-the-d3d9-gpu (%s)\n", dwhy);
         test_skip("sh_d3d11");
      } else if (!ok && g_9on12 && hr == (HRESULT)0x80070057) {
         printf("  share: SKIP sh_d3d11 reason=d3d9on12-shared-handle-not-d3dkmt hr=0x%08lx "
                "(D3D9On12 shared handles cannot be opened by D3D11)\n", (unsigned long)hr);
         test_skip("sh_d3d11");
      } else {
         test_result(ok, "sh_d3d11");
      }
   } else {
      test_skip("sh_d3d11");
   }

   /* 反向：D3D11 建 MISC_SHARED 纹理、画同样图样，D3D9Ex 按句柄打开并读回 */
   g_step = "sh_d3d9";
   {
      ID3D11Device *d11 = NULL;
      ID3D11DeviceContext *c11 = NULL;
      char dwhy[256];
      ok = 0;
      hr = E_FAIL;
      made = sh_make_d3d11(&id9, &luid, &d11, &c11, dwhy, sizeof(dwhy));
      if (made < 0) {
         snprintf(why, sizeof(why), "d3d11 adapter: %s", dwhy);
         printf("  share: d3d11 adapter for sh_d3d9 not found: %s\n", dwhy);
      } else if (!made) {
         snprintf(why, sizeof(why), "d3d11 device: %s", dwhy);
         printf("  share: d3d11 device for sh_d3d9 failed: %s\n", dwhy);
      } else {
         D3D11_TEXTURE2D_DESC td;
         ID3D11Texture2D *t11 = NULL;
         HANDLE h11 = NULL;
         memset(&td, 0, sizeof(td));
         td.Width = SH_TEX_W;
         td.Height = SH_TEX_H;
         td.MipLevels = 1;
         td.ArraySize = 1;
         td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
         td.SampleDesc.Count = 1;
         td.Usage = D3D11_USAGE_DEFAULT;
         /* 绑定恰为 RENDER_TARGET|SHADER_RESOURCE：D3D11 运行时只在这一组合（或内核驱动声明了
            DisplayableSupported）时才把 D3D9 要核对的宽、高与格式写进运行时私有数据，声明前板上
            只有这一组合打得开。只绑 RENDER_TARGET 的情形由 sh_rt_only_record 按查到的
            DisplayableSupported 计判或只记一行 */
         td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
         td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
         hr = d11->lpVtbl->CreateTexture2D(d11, &td, NULL, &t11);
         printf("  share: D3D11 CreateTexture2D(MISC_SHARED B8G8R8A8) hr=0x%08lx tex=%p\n", (unsigned long)hr,
                (void *)t11);
         if (SUCCEEDED(hr) && t11) {
            ok = sh_fill_d3d11(d11, c11, t11, &step, &last);
            printf("  share: d3d11 fill step=%s hr=0x%08lx\n", ok ? "ok" : step, (unsigned long)last);
            if (ok) {
               ok = sh_d3d11_wait(d11, c11, &last);
               printf("  share: d3d11 wait %s hr=0x%08lx\n", ok ? "complete" : "incomplete",
                      (unsigned long)last);
               if (!ok)
                  snprintf(why, sizeof(why), "d3d11 wait incomplete hr=0x%08lx", (unsigned long)last);
            } else {
               snprintf(why, sizeof(why), "d3d11 fill step=%s hr=0x%08lx", step, (unsigned long)last);
            }
         } else {
            snprintf(why, sizeof(why), "D3D11 CreateTexture2D hr=0x%08lx", (unsigned long)hr);
         }
         if (ok) {
            IDXGIResource *res = NULL;
            hr = t11->lpVtbl->QueryInterface(t11, &IID_IDXGIResource, (void **)&res);
            if (SUCCEEDED(hr) && res) {
               hr = res->lpVtbl->GetSharedHandle(res, &h11);
               printf("  share: D3D11 GetSharedHandle hr=0x%08lx handle=0x%llx\n", (unsigned long)hr,
                      (unsigned long long)(uintptr_t)h11);
               res->lpVtbl->Release(res);
            } else {
               printf("  share: QueryInterface(IDXGIResource) hr=0x%08lx\n", (unsigned long)hr);
            }
         }
         if (ok && h11) {
            HANDLE href = h11;
            /* D3D9 运行时在内核打开之后核对运行时私有数据，不合就不调驱动；先打出内核侧记录 */
            sh_kmt_dump("d3d11-created", &luid, h11, 1, NULL, 0);
            hr = dev->lpVtbl->CreateTexture(dev, SH_TEX_W, SH_TEX_H, 1, D3DUSAGE_RENDERTARGET,
                                            D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex_open, &href);
            printf("  share: D3D9 CreateTexture(open d3d11 handle 0x%llx) hr=0x%08lx tex=%p\n",
                   (unsigned long long)(uintptr_t)h11, (unsigned long)hr, (void *)tex_open);
            if (SUCCEEDED(hr) && tex_open) {
               hr = tex_open->lpVtbl->GetSurfaceLevel(tex_open, 0, &surf_open);
               if (SUCCEEDED(hr) && surf_open)
                  ok = sh_read_quad(dev, surf_open, why, sizeof(why), &last);
               else
                  snprintf(why, sizeof(why), "GetSurfaceLevel hr=0x%08lx", (unsigned long)hr);
            } else {
               ok = 0;
               snprintf(why, sizeof(why), "D3D9 CreateTexture(open) hr=0x%08lx", (unsigned long)hr);
            }
         } else if (!h11 && ok) {
            ok = 0;
            snprintf(why, sizeof(why), "no D3D11 shared handle");
         }
         printf("  share: D3D9 read of the D3D11 shared texture %s %s\n", ok ? "match" : "mismatch",
                ok ? "" : why);
         sh_rt_only_record(dev, d11, &luid);
         if (t11)
            t11->lpVtbl->Release(t11);
         c11->lpVtbl->Release(c11);
         d11->lpVtbl->Release(d11);
      }
      if (made < 0) {
         printf("  share: SKIP sh_d3d9 reason=no-dxgi-adapter-for-the-d3d9-gpu (%s)\n", dwhy);
         test_skip("sh_d3d9");
      } else if (!ok && g_9on12 && hr == (HRESULT)0x80070057) {
         printf("  share: SKIP sh_d3d9 reason=d3d9on12-shared-handle-not-d3dkmt hr=0x%08lx "
                "(D3D9On12 cannot open a D3D11 shared handle)\n", (unsigned long)hr);
         test_skip("sh_d3d9");
      } else {
         test_result(ok, "sh_d3d9");
      }
   }

   /* 第三路：D3D12 用户态驱动建的纹理经 D3D11On12 以旧式句柄交出来，D3D9Ex 打开并读回。
      建法与 D3D11 一侧相同（填充用 sh_fill_d3d11、等待用 sh_d3d11_wait），只把设备换成同一块 GPU
      上的 D3D12 设备加 D3D11On12 设备：D3D12 用户态驱动建的资源在资源级私有数据里带共享描述块，
      D3D9 驱动按描述块还原格式、宽高与级数。这一项也是这类句柄在电脑上到底放不放行的记录：D3D9 运行时
      自己核对不过时回 0x80070057，驱动一个入口都收不到。 */
   g_step = "sh_d3d12";
   {
      ID3D12Device *d12 = NULL;
      ID3D12CommandQueue *q12 = NULL;
      ID3D11Device *d11 = NULL;
      ID3D11DeviceContext *c11 = NULL;
      ID3D11Texture2D *t11 = NULL;
      IDirect3DTexture9 *tex_d12 = NULL;
      IDirect3DSurface9 *surf_d12 = NULL;
      HANDLE h12 = NULL;
      HRESULT hr_open = E_FAIL;
      char skip[320];
      char dwhy[256];
      int st;

      ok = 0;
      st = sh_make_d3d12on12(&id9, &d12, &q12, &d11, &c11, skip, sizeof(skip), dwhy, sizeof(dwhy));
      if (st < 0) {
         printf("  share: SKIP sh_d3d12 reason=%s\n", skip);
         test_skip("sh_d3d12");
      } else if (st == 0) {
         snprintf(why, sizeof(why), "d3d12 device stack: %s", dwhy);
         printf("  share: d3d12 device stack for sh_d3d12 failed: %s\n", dwhy);
         test_result(0, "sh_d3d12");
      } else {
         D3D11_TEXTURE2D_DESC td;
         memset(&td, 0, sizeof(td));
         td.Width = SH_TEX_W;
         td.Height = SH_TEX_H;
         td.MipLevels = 1;
         td.ArraySize = 1;
         td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
         td.SampleDesc.Count = 1;
         td.Usage = D3D11_USAGE_DEFAULT;
         /* 与 sh_d3d9 同一组合：渲染目标加着色器资源，映射层据此给 D3D12 一侧的资源描述带上同样的
            资源标志，驱动写出的共享描述块因此带 RENDER_TARGET 与 SHADER_RESOURCE */
         td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
         td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
         step = "create";
         hr = d11->lpVtbl->CreateTexture2D(d11, &td, NULL, &t11);
         printf("  share: D3D11On12 CreateTexture2D(MISC_SHARED B8G8R8A8) hr=0x%08lx tex=%p\n", (unsigned long)hr,
                (void *)t11);
         if (SUCCEEDED(hr) && t11) {
            ok = sh_fill_d3d11(d11, c11, t11, &step, &last);
            printf("  share: d3d12 fill step=%s hr=0x%08lx\n", ok ? "ok" : step, (unsigned long)last);
            if (ok) {
               ok = sh_d3d11_wait(d11, c11, &last);
               printf("  share: d3d12 wait %s hr=0x%08lx\n", ok ? "complete" : "incomplete",
                      (unsigned long)last);
               if (!ok)
                  snprintf(why, sizeof(why), "d3d12 wait incomplete hr=0x%08lx", (unsigned long)last);
            } else {
               snprintf(why, sizeof(why), "d3d12 fill step=%s hr=0x%08lx", step, (unsigned long)last);
            }
         } else {
            snprintf(why, sizeof(why), "D3D11On12 CreateTexture2D hr=0x%08lx", (unsigned long)hr);
         }
         if (ok) {
            IDXGIResource *res = NULL;
            hr = t11->lpVtbl->QueryInterface(t11, &IID_IDXGIResource, (void **)&res);
            if (SUCCEEDED(hr) && res) {
               hr = res->lpVtbl->GetSharedHandle(res, &h12);
               printf("  share: D3D11On12 GetSharedHandle hr=0x%08lx handle=0x%llx\n", (unsigned long)hr,
                      (unsigned long long)(uintptr_t)h12);
               res->lpVtbl->Release(res);
            } else {
               printf("  share: QueryInterface(IDXGIResource) hr=0x%08lx\n", (unsigned long)hr);
            }
            if (!h12) {
               ok = 0;
               snprintf(why, sizeof(why), "D3D11On12 GetSharedHandle hr=0x%08lx", (unsigned long)hr);
            }
         }
         if (ok) {
            HANDLE href = h12;
            /* 记录行：这类句柄的运行时私有数据在电脑上是什么形状，板上逐字段对照用 */
            sh_kmt_dump("d3d12-created", &luid, h12, 1, NULL, 0);
            step = "open";
            hr = dev->lpVtbl->CreateTexture(dev, SH_TEX_W, SH_TEX_H, 1, D3DUSAGE_RENDERTARGET,
                                            D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex_d12, &href);
            hr_open = hr;
            printf("  share: D3D9 CreateTexture(open d3d12 handle 0x%llx) hr=0x%08lx tex=%p\n",
                   (unsigned long long)(uintptr_t)h12, (unsigned long)hr, (void *)tex_d12);
            if (SUCCEEDED(hr) && tex_d12) {
               hr = tex_d12->lpVtbl->GetSurfaceLevel(tex_d12, 0, &surf_d12);
               if (SUCCEEDED(hr) && surf_d12)
                  ok = sh_read_quad(dev, surf_d12, why, sizeof(why), &last);
               else
                  snprintf(why, sizeof(why), "GetSurfaceLevel hr=0x%08lx", (unsigned long)hr);
            } else {
               snprintf(why, sizeof(why), "D3D9 CreateTexture(open) hr=0x%08lx", (unsigned long)hr);
            }
            printf("  share: D3D9 read of the D3D12 shared texture %s %s\n", ok ? "match" : "mismatch",
                   ok ? "" : why);
         }
         /* 打开这一步回 0x80070057 说明 D3D9 运行时在内核打开之后按运行时私有数据核对就拒了，
            没有调驱动：与 sh_d3d9 同一口径，只在 -9on12/-warp 下记 SKIP */
         if (!ok && g_9on12 && hr_open == (HRESULT)0x80070057) {
            printf("  share: SKIP sh_d3d12 reason=d3d9on12-shared-handle-not-d3dkmt hr=0x%08lx "
                   "(the D3D9 runtime rejected the handle before calling the driver)\n",
                   (unsigned long)hr_open);
            test_skip("sh_d3d12");
         } else {
            test_result(ok, "sh_d3d12");
         }
      }
      if (surf_d12)
         surf_d12->lpVtbl->Release(surf_d12);
      if (tex_d12)
         tex_d12->lpVtbl->Release(tex_d12);
      if (t11)
         t11->lpVtbl->Release(t11);
      if (c11)
         c11->lpVtbl->Release(c11);
      if (d11)
         d11->lpVtbl->Release(d11);
      if (q12)
         q12->lpVtbl->Release(q12);
      if (d12)
         d12->lpVtbl->Release(d12);
   }

   /* 第四路与第五路：D3D12 驱动建的 FP16 与 sRGB 纹理（同一台 D3D11On12 设备建两张）。
     两项共用一台 D3D12 设备加一台 D3D11On12 设备：建设备失败时两项一起记 SKIP 或 FAIL。 */
   g_step = "sh_d12_f16";
   {
      ID3D12Device *d12 = NULL;
      ID3D12CommandQueue *q12 = NULL;
      ID3D11Device *d11 = NULL;
      ID3D11DeviceContext *c11 = NULL;
      char skip[320], dwhy[256];
      int st;

      st = sh_make_d3d12on12(&id9, &d12, &q12, &d11, &c11, skip, sizeof(skip), dwhy, sizeof(dwhy));
      if (st < 0) {
         printf("  share: SKIP sh_d12_f16 reason=%s\n", skip);
         test_skip("sh_d12_f16");
         printf("  share: SKIP sh_d12_srgb reason=%s\n", skip);
         test_skip("sh_d12_srgb");
      } else if (st == 0) {
         printf("  share: d3d12 device stack for sh_d12_f16 and sh_d12_srgb failed: %s\n", dwhy);
         test_result(0, "sh_d12_f16");
         test_result(0, "sh_d12_srgb");
      } else {
         sh_other_api_item(d9, dev, d11, c11, &g_sh_fmt_f16, &luid, "sh_d12_f16", "d3d12", "D3D11On12",
                           "d3d12-f16-created", 0);
         g_step = "sh_d12_srgb";
         sh_other_api_item(d9, dev, d11, c11, &g_sh_fmt_srgb, &luid, "sh_d12_srgb", "d3d12", "D3D11On12",
                           "d3d12-srgb-created", 1);
         sh_srgb_records(dev, d11);
      }
      if (c11)
         c11->lpVtbl->Release(c11);
      if (d11)
         d11->lpVtbl->Release(d11);
      if (q12)
         q12->lpVtbl->Release(q12);
      if (d12)
         d12->lpVtbl->Release(d12);
   }

   /* 第六路至第八路：D3D11 建的 FP16 与 sRGB 纹理，以及 D3D9 自建的共享 FP16 纹理交 D3D11 打开。
     三项共用一台 D3D11 设备：建设备失败时三项一起记 SKIP 或 FAIL。 */
   g_step = "sh_d11_f16";
   {
      ID3D11Device *d11 = NULL;
      ID3D11DeviceContext *c11 = NULL;
      char dwhy[256];
      int made;

      made = sh_make_d3d11(&id9, &luid, &d11, &c11, dwhy, sizeof(dwhy));
      if (made < 0) {
         printf("  share: SKIP sh_d11_f16 reason=no-dxgi-adapter-for-the-d3d9-gpu (%s)\n", dwhy);
         test_skip("sh_d11_f16");
         printf("  share: SKIP sh_d11_srgb reason=no-dxgi-adapter-for-the-d3d9-gpu (%s)\n", dwhy);
         test_skip("sh_d11_srgb");
         printf("  share: SKIP sh_d9_f16 reason=no-dxgi-adapter-for-the-d3d9-gpu (%s)\n", dwhy);
         test_skip("sh_d9_f16");
      } else if (made == 0) {
         printf("  share: d3d11 device for sh_d11_f16, sh_d11_srgb and sh_d9_f16 failed: %s\n", dwhy);
         test_result(0, "sh_d11_f16");
         test_result(0, "sh_d11_srgb");
         test_result(0, "sh_d9_f16");
      } else {
         sh_other_api_item(d9, dev, d11, c11, &g_sh_fmt_f16, &luid, "sh_d11_f16", "d3d11", "D3D11",
                           "d3d11-f16-created", 0);
         g_step = "sh_d11_srgb";
         sh_other_api_item(d9, dev, d11, c11, &g_sh_fmt_srgb, &luid, "sh_d11_srgb", "d3d11", "D3D11",
                           "d3d11-srgb-created", 0);
         g_step = "sh_d9_f16";
         sh_d9_f16_item(d9, dev, d11, c11, &luid);
      }
      if (c11)
         c11->lpVtbl->Release(c11);
      if (d11)
         d11->lpVtbl->Release(d11);
   }

   /* 第九路：打开不带 RKG_ALLOC_PRIV2 的共享句柄（WARP 设备建的分配）。判据要拿本进程那张共享纹理
      作对照，它没建起来时这一项 SKIP */
   g_step = "sh_open_nopriv";
   if (surf) {
      sh_open_nopriv_item(dev, surf, &luid);
   } else {
      test_skip("sh_open_nopriv");
   }

   if (surf_open)
      surf_open->lpVtbl->Release(surf_open);
   if (tex_open)
      tex_open->lpVtbl->Release(tex_open);
   if (surf)
      surf->lpVtbl->Release(surf);
   if (tex)
      tex->lpVtbl->Release(tex);
   if (dev)
      dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -mpo：9_3 与 11_x 两个 D3D11 设备的叠加能力、核对与呈现时长 --------------------------------------
 *
 * 用两个设备的原因：D3D9 驱动接口上的叠加、直接翻转与呈现时长入口由功能等级 9_x 的 D3D11 设备经
 * 10Level9 层调用（dwm 在 DDI 高于 9.3 的硬件上不调 D3D9 的 CheckDirectFlipSupport，见
 * ext-src/ms-ddi-d3d9-mpo-opt/nc-d3dumddi-pfnd3dddi_checkdirectflipsupport.md）；11_x 设备走 D3D11 一侧的
 * 同名入口。两个设备在同一块 GPU 上回答同一组问题，答案应逐项相同；不同就是两侧的换算分叉了。
 *
 * 画面：不显示窗口、不交帧。D3D9Ex 的一项用隐藏焦点窗口建设备（CreateDeviceEx 必须给焦点窗口）；
 * 合成交换链只建对象、从不 Present。本子命令不向屏上画任何内容。
 */
#define MPO_SWAP_W 64u /* 合成交换链的尺寸：只要一个合法的两缓冲链，取 IDXGISwapChainMedia */
#define MPO_SWAP_H 64u

/* 与 D3D9 适配器同一块 GPU 的 DXGI 适配器：先按厂商号与设备号找，对不上再按描述串找（与 -share 的
   sh_pick_adapter 同一选法；不按 LUID 找的理由见那里的注释）。找不到时写原因、回 NULL。 */
static IDXGIAdapter *
mpo_pick_adapter(const D3DADAPTER_IDENTIFIER9 *id9, char *desc, size_t descsz, const char **how, char *why,
                 size_t whysz)
{
   IDXGIFactory1 *f1 = NULL;
   IDXGIAdapter *found = NULL;
   IDXGIAdapter *by_name = NULL;
   HRESULT hr;

   desc[0] = 0;
   *how = "none";
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&f1);
   if (FAILED(hr) || !f1) {
      snprintf(why, whysz, "CreateDXGIFactory1 hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   for (UINT i = 0;; i++) {
      IDXGIAdapter *a = NULL;
      DXGI_ADAPTER_DESC d;
      char name[sizeof(d.Description)];

      if (f1->lpVtbl->EnumAdapters(f1, i, &a) != S_OK)
         break;
      memset(&d, 0, sizeof(d));
      a->lpVtbl->GetDesc(a, &d);
      snprintf(name, sizeof(name), "%ls", d.Description);
      printf("D9P-MPO adapter=%u test=mpo_level dxgi_adapter[%u] vendor=0x%04x device=0x%04x desc=\"%s\"\n",
             g_adapter, i, d.VendorId, d.DeviceId, name);
      if (!found && d.VendorId == id9->VendorId && d.DeviceId == id9->DeviceId) {
         found = a;
         *how = "vendor+device";
      } else if (!by_name && _stricmp(name, id9->Description) == 0) {
         by_name = a;
      } else {
         a->lpVtbl->Release(a);
      }
   }
   if (!found && by_name) {
      found = by_name;
      by_name = NULL;
      *how = "description";
   }
   if (by_name)
      by_name->lpVtbl->Release(by_name);
   if (!found)
      snprintf(why, whysz, "no DXGI adapter with vendor=0x%04lx device=0x%04lx or desc=\"%s\" (the D3D9 adapter[%u])",
               (unsigned long)id9->VendorId, (unsigned long)id9->DeviceId, id9->Description, g_adapter);
   if (found) {
      DXGI_ADAPTER_DESC d;
      memset(&d, 0, sizeof(d));
      found->lpVtbl->GetDesc(found, &d);
      snprintf(desc, descsz, "%ls", d.Description);
   }
   f1->lpVtbl->Release(f1);
   return found;
}

/* 在 DXGI 适配器上按给定功能等级建 D3D11 设备与立即上下文。D3D11CreateDevice 与 -share 一样从
   d3d11.dll 动态取，探针不链 d3d11.lib。带 BGRA 支持标志：合成交换链按 B8G8R8A8 建。
   回 1 = 建成；0 = 建设备失败；-1 = 取不到 d3d11.dll 或其入口。 */
static int
mpo_make_device(IDXGIAdapter *ad, const D3D_FEATURE_LEVEL *levels, UINT nlevels, ID3D11Device **dev,
                ID3D11DeviceContext **ctx, D3D_FEATURE_LEVEL *got, HRESULT *hr_out)
{
   D3D_FEATURE_LEVEL reach = (D3D_FEATURE_LEVEL)0;
   HRESULT hr;

   *dev = NULL;
   *ctx = NULL;
   *got = (D3D_FEATURE_LEVEL)0;
   *hr_out = E_FAIL;
   if (!sh_load_d3d11())
      return -1;
   hr = g_d3d11_create(ad, D3D_DRIVER_TYPE_UNKNOWN, NULL, D3D11_CREATE_DEVICE_BGRA_SUPPORT, levels, nlevels,
                       D3D11_SDK_VERSION, dev, &reach, ctx);
   *hr_out = hr;
   if (FAILED(hr) || !*dev || !*ctx) {
      if (*dev)
         (*dev)->lpVtbl->Release(*dev);
      if (*ctx)
         (*ctx)->lpVtbl->Release(*ctx);
      *dev = NULL;
      *ctx = NULL;
      return 0;
   }
   *got = reach;
   return 1;
}

/* 设备的第一个 DXGI 输出。取不到时 why 写走到哪一步与返回码，回 NULL。 */
static IDXGIOutput *
mpo_first_output(ID3D11Device *dev, char *why, size_t whysz)
{
   IDXGIDevice *gd = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIOutput *out = NULL;
   HRESULT hr;

   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&gd);
   if (FAILED(hr) || !gd) {
      snprintf(why, whysz, "QueryInterface(IDXGIDevice) hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   hr = gd->lpVtbl->GetAdapter(gd, &ad);
   gd->lpVtbl->Release(gd);
   if (FAILED(hr) || !ad) {
      snprintf(why, whysz, "IDXGIDevice::GetAdapter hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   hr = ad->lpVtbl->EnumOutputs(ad, 0, &out);
   ad->lpVtbl->Release(ad);
   if (FAILED(hr) || !out) {
      snprintf(why, whysz, "IDXGIAdapter::EnumOutputs(0) hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   return out;
}

/* 在设备上建一个 64x64 两缓冲的合成交换链，取 IDXGISwapChainMedia。合成交换链归 DWM 取帧，本探针
   从不 Present。取不到时 why 写走到哪一步与返回码，回 NULL。 */
static IDXGISwapChainMedia *
mpo_make_swapchain_media(ID3D11Device *dev, char *why, size_t whysz)
{
   DXGI_SWAP_CHAIN_DESC1 d;
   IDXGIDevice *gd = NULL;
   IDXGIAdapter *ad = NULL;
   IDXGIFactory2 *f2 = NULL;
   IDXGISwapChain1 *sc = NULL;
   IDXGISwapChainMedia *media = NULL;
   HRESULT hr;

   memset(&d, 0, sizeof(d));
   d.Width = MPO_SWAP_W;
   d.Height = MPO_SWAP_H;
   d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   d.SampleDesc.Count = 1;
   d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
   d.BufferCount = 2;
   d.Scaling = DXGI_SCALING_STRETCH;
   d.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
   d.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

   hr = dev->lpVtbl->QueryInterface(dev, &IID_IDXGIDevice, (void **)&gd);
   if (FAILED(hr) || !gd) {
      snprintf(why, whysz, "QueryInterface(IDXGIDevice) hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   hr = gd->lpVtbl->GetAdapter(gd, &ad);
   gd->lpVtbl->Release(gd);
   if (FAILED(hr) || !ad) {
      snprintf(why, whysz, "IDXGIDevice::GetAdapter hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   hr = ad->lpVtbl->GetParent(ad, &IID_IDXGIFactory2, (void **)&f2);
   ad->lpVtbl->Release(ad);
   if (FAILED(hr) || !f2) {
      snprintf(why, whysz, "IDXGIAdapter::GetParent(IDXGIFactory2) hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   hr = f2->lpVtbl->CreateSwapChainForComposition(f2, (IUnknown *)dev, &d, NULL, &sc);
   f2->lpVtbl->Release(f2);
   if (FAILED(hr) || !sc) {
      snprintf(why, whysz, "CreateSwapChainForComposition hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   hr = sc->lpVtbl->QueryInterface(sc, &IID_IDXGISwapChainMedia, (void **)&media);
   sc->lpVtbl->Release(sc);
   if (FAILED(hr) || !media) {
      snprintf(why, whysz, "QueryInterface(IDXGISwapChainMedia) hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   return media;
}

/* 取两个设备的第一个输出上 IDXGIOutput3；失败时打一行原因、回 NULL。格式核对用它。 */
static IDXGIOutput3 *
mpo_output3(ID3D11Device *dev, const char *side, const char *test)
{
   char why[256];
   IDXGIOutput *out = mpo_first_output(dev, why, sizeof(why));
   IDXGIOutput3 *o3 = NULL;
   HRESULT hr;

   if (!out) {
      printf("D9P-MPO adapter=%u test=%s side=%s reason=no-output (%s)\n", g_adapter, test, side, why);
      return NULL;
   }
   hr = out->lpVtbl->QueryInterface(out, &IID_IDXGIOutput3, (void **)&o3);
   out->lpVtbl->Release(out);
   if (FAILED(hr) || !o3) {
      printf("D9P-MPO adapter=%u test=%s side=%s reason=no-IDXGIOutput3 hr=0x%08lx\n", g_adapter, test, side,
             (unsigned long)hr);
      return NULL;
   }
   return o3;
}

static void
run_mpo(IDirect3D9Ex *d9)
{
   static const DXGI_FORMAT formats[4] = { DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM,
                                          DXGI_FORMAT_B8G8R8X8_UNORM, DXGI_FORMAT_NV12 };
   static const char *format_names[4] = { "B8G8R8A8_UNORM", "R8G8B8A8_UNORM", "B8G8R8X8_UNORM", "NV12" };
   /* 呈现时长用微秒：166667 = 60 Hz、83333 = 120 Hz 的一帧，0 = 由运行时选 */
   static const UINT requests[3] = { 166667u, 83333u, 0u };
   static const D3D_FEATURE_LEVEL levels93[1] = { D3D_FEATURE_LEVEL_9_3 };
   static const D3D_FEATURE_LEVEL levels11[3] = { D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0,
                                                  D3D_FEATURE_LEVEL_10_1 };
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   D3DADAPTER_IDENTIFIER9 id9;
   IDXGIAdapter *ad = NULL;
   ID3D11Device *dev93 = NULL, *dev11 = NULL;
   ID3D11DeviceContext *ctx93 = NULL, *ctx11 = NULL;
   D3D_FEATURE_LEVEL fl93 = (D3D_FEATURE_LEVEL)0, fl11 = (D3D_FEATURE_LEVEL)0;
   HRESULT hr, hr93 = E_FAIL, hr11 = E_FAIL;
   char desc[160];
   char why[256];
   const char *how = "none";
   int made93, made11;

   g_step = "mpo_adapter";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip_reason("mpo_level", "no-adapter");
      test_skip_reason("mpo_support", "no-adapter");
      test_skip_reason("mpo_check", "no-adapter");
      test_skip_reason("mpo_pdur", "no-adapter");
      test_skip_reason("mpo_d9ex", "no-adapter");
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("D9P-MPO adapter=%u test=adapter_enum adapters=%u\n", g_adapter, n);

   memset(&id9, 0, sizeof(id9));
   g_step = "mpo_adapter_ident";
   hr = d9->lpVtbl->GetAdapterIdentifier(d9, g_adapter, 0, &id9);
   printf("D9P-MPO adapter=%u test=mpo_level d3d9_ident hr=0x%08lx vendor=0x%04lx device=0x%04lx desc=\"%s\"\n",
          g_adapter, (unsigned long)hr, (unsigned long)id9.VendorId, (unsigned long)id9.DeviceId,
          SUCCEEDED(hr) ? id9.Description : "?");

   desc[0] = 0;
   ad = mpo_pick_adapter(&id9, desc, sizeof(desc), &how, why, sizeof(why));
   if (!ad)
      printf("D9P-MPO adapter=%u test=mpo_level no_dxgi_adapter reason=%s\n", g_adapter, why);
   else
      printf("D9P-MPO adapter=%u test=mpo_level dxgi_match=%s desc=\"%s\"\n", g_adapter, how, desc);

   /* 9_3 设备是被测侧（D3D9 驱动接口经 10Level9 层），11_x 设备是对照侧（D3D11 一侧的同名入口） */
   g_step = "mpo_level";
   made93 = ad ? mpo_make_device(ad, levels93, 1, &dev93, &ctx93, &fl93, &hr93) : 0;
   made11 = ad ? mpo_make_device(ad, levels11, 3, &dev11, &ctx11, &fl11, &hr11) : 0;
   printf("D9P-MPO adapter=%u test=mpo_level side=9_3 hr=0x%08lx fl=0x%x dev=%p ctx=%p%s\n", g_adapter,
          (unsigned long)hr93, (unsigned)fl93, (void *)dev93, (void *)ctx93,
          made93 < 0 ? " reason=d3d11-export-missing" : "");
   printf("D9P-MPO adapter=%u test=mpo_level side=11_x hr=0x%08lx fl=0x%x dev=%p ctx=%p%s\n", g_adapter,
          (unsigned long)hr11, (unsigned)fl11, (void *)dev11, (void *)ctx11,
          made11 < 0 ? " reason=d3d11-export-missing" : "");
   /* 两个设备都要建出来：少一侧就没有可比的对象，后面三项记 SKIP */
   test_result(made93 == 1 && made11 == 1, "mpo_level");
   if (ad)
      ad->lpVtbl->Release(ad);

   /* 叠加能力：给同一块 GPU 上的同一个输出问 SupportsOverlays，两边应回同样的 hr 与布尔值 */
   g_step = "mpo_support";
   if (!made93 || !made11) {
      printf("D9P-MPO adapter=%u test=mpo_support reason=no_device 9_3=%d 11_x=%d\n", g_adapter, made93 == 1,
             made11 == 1);
      test_skip_reason("mpo_support", "no_device");
   } else {
      char w93[256], w11[256];
      IDXGIOutput *o93 = mpo_first_output(dev93, w93, sizeof(w93));
      IDXGIOutput *o11 = mpo_first_output(dev11, w11, sizeof(w11));
      BOOL s93 = FALSE, s11 = FALSE;
      int ok93 = 0, ok11 = 0;

      if (o93) {
         IDXGIOutput2 *o2 = NULL;
         HRESULT q = o93->lpVtbl->QueryInterface(o93, &IID_IDXGIOutput2, (void **)&o2);
         if (SUCCEEDED(q) && o2) {
            s93 = o2->lpVtbl->SupportsOverlays(o2); /* IDXGIOutput2 的这一入口直接回 BOOL，没有 hr */
            ok93 = 1;
            o2->lpVtbl->Release(o2);
         } else {
            printf("D9P-MPO adapter=%u test=mpo_support side=9_3 reason=no-IDXGIOutput2 hr=0x%08lx\n", g_adapter,
                   (unsigned long)q);
         }
         o93->lpVtbl->Release(o93);
      } else {
         printf("D9P-MPO adapter=%u test=mpo_support side=9_3 reason=no-output (%s)\n", g_adapter, w93);
      }
      if (o11) {
         IDXGIOutput2 *o2 = NULL;
         HRESULT q = o11->lpVtbl->QueryInterface(o11, &IID_IDXGIOutput2, (void **)&o2);
         if (SUCCEEDED(q) && o2) {
            s11 = o2->lpVtbl->SupportsOverlays(o2);
            ok11 = 1;
            o2->lpVtbl->Release(o2);
         } else {
            printf("D9P-MPO adapter=%u test=mpo_support side=11_x reason=no-IDXGIOutput2 hr=0x%08lx\n", g_adapter,
                   (unsigned long)q);
         }
         o11->lpVtbl->Release(o11);
      } else {
         printf("D9P-MPO adapter=%u test=mpo_support side=11_x reason=no-output (%s)\n", g_adapter, w11);
      }
      printf("D9P-MPO adapter=%u test=mpo_support side=9_3 supported=%d\n", g_adapter, (int)s93);
      printf("D9P-MPO adapter=%u test=mpo_support side=11_x supported=%d\n", g_adapter, (int)s11);
      test_result(ok93 && ok11 && s93 == s11, "mpo_support");
   }

   /* 格式核对：同一组格式问 CheckOverlaySupport，两边应回同样的 hr 与标志位 */
   g_step = "mpo_check";
   if (!made93 || !made11) {
      printf("D9P-MPO adapter=%u test=mpo_check reason=no_device 9_3=%d 11_x=%d\n", g_adapter, made93 == 1,
             made11 == 1);
      test_skip_reason("mpo_check", "no_device");
   } else {
      IDXGIOutput3 *o93 = mpo_output3(dev93, "9_3", "mpo_check");
      IDXGIOutput3 *o11 = mpo_output3(dev11, "11_x", "mpo_check");
      int ok = 1;

      for (unsigned i = 0; i < 4; i++) {
         UINT f93 = 0, f11 = 0;
         HRESULT c93 = E_FAIL, c11 = E_FAIL;
         if (o93)
            c93 = o93->lpVtbl->CheckOverlaySupport(o93, formats[i], (IUnknown *)dev93, &f93);
         if (o11)
            c11 = o11->lpVtbl->CheckOverlaySupport(o11, formats[i], (IUnknown *)dev11, &f11);
         printf("D9P-MPO adapter=%u test=mpo_check fmt=%s side=9_3 hr=0x%08lx flags=0x%lx\n", g_adapter,
                format_names[i], (unsigned long)c93, (unsigned long)f93);
         printf("D9P-MPO adapter=%u test=mpo_check fmt=%s side=11_x hr=0x%08lx flags=0x%lx\n", g_adapter,
                format_names[i], (unsigned long)c11, (unsigned long)f11);
         if (!o93 || !o11 || c93 != c11 || f93 != f11)
            ok = 0;
      }
      if (o93)
         o93->lpVtbl->Release(o93);
      if (o11)
         o11->lpVtbl->Release(o11);
      test_result(ok, "mpo_check");
   }

   /* 呈现时长：两边各建一个合成交换链取 IDXGISwapChainMedia，三个请求值的最接近值应相同 */
   g_step = "mpo_pdur";
   if (!made93 || !made11) {
      printf("D9P-MPO adapter=%u test=mpo_pdur reason=no_device 9_3=%d 11_x=%d\n", g_adapter, made93 == 1,
             made11 == 1);
      test_skip_reason("mpo_pdur", "no_device");
   } else {
      char w93[256], w11[256];
      IDXGISwapChainMedia *m93 = mpo_make_swapchain_media(dev93, w93, sizeof(w93));
      IDXGISwapChainMedia *m11 = mpo_make_swapchain_media(dev11, w11, sizeof(w11));

      if (!m93 || !m11) {
         if (!m93)
            printf("D9P-MPO adapter=%u test=mpo_pdur side=9_3 reason=no_swapchain_media (%s)\n", g_adapter, w93);
         if (!m11)
            printf("D9P-MPO adapter=%u test=mpo_pdur side=11_x reason=no_swapchain_media (%s)\n", g_adapter, w11);
         test_skip_reason("mpo_pdur", "no_swapchain_media");
      } else {
         int ok = 1;
         for (unsigned i = 0; i < 3; i++) {
            UINT a93 = 0, b93 = 0, a11 = 0, b11 = 0;
            HRESULT h93 = m93->lpVtbl->CheckPresentDurationSupport(m93, requests[i], &a93, &b93);
            HRESULT h11 = m11->lpVtbl->CheckPresentDurationSupport(m11, requests[i], &a11, &b11);
            printf("D9P-MPO adapter=%u test=mpo_pdur request_us=%lu side=9_3 hr=0x%08lx closest1=%lu closest2=%lu\n",
                   g_adapter, (unsigned long)requests[i], (unsigned long)h93, (unsigned long)a93,
                   (unsigned long)b93);
            printf("D9P-MPO adapter=%u test=mpo_pdur request_us=%lu side=11_x hr=0x%08lx closest1=%lu closest2=%lu\n",
                   g_adapter, (unsigned long)requests[i], (unsigned long)h11, (unsigned long)a11,
                   (unsigned long)b11);
            if (h93 != h11 || a93 != a11 || b93 != b11)
               ok = 0;
         }
         test_result(ok, "mpo_pdur");
      }
      if (m93)
         m93->lpVtbl->Release(m93);
      if (m11)
         m11->lpVtbl->Release(m11);
   }

   /* D3D9Ex 设备不交帧时的建毁：D3DSWAPEFFECT_FLIPEX 是 D3D9Ex 的换帧方式，建得出来才谈得上叠加 */
   g_step = "mpo_d9ex";
   {
      IDirect3D9Ex *dex = NULL;
      IDirect3DDevice9Ex *ddev = NULL;
      D3DPRESENT_PARAMETERS pp;
      D3DCAPS9 caps;
      HRESULT hr_runtime = E_FAIL, hr_dev = E_FAIL, hr_caps = E_FAIL;
      HWND w = make_focus_window();

      if (!w) {
         printf("ERROR: CreateWindowExA for the focus window failed gle=%lu\n", (unsigned long)GetLastError());
      } else {
         memset(&pp, 0, sizeof(pp));
         pp.Windowed = TRUE;
         pp.SwapEffect = D3DSWAPEFFECT_FLIPEX;
         pp.BackBufferCount = 1;
         pp.BackBufferFormat = D3DFMT_UNKNOWN;
         pp.hDeviceWindow = w;
         hr_runtime = Direct3DCreate9Ex(D3D_SDK_VERSION, &dex);
         if (SUCCEEDED(hr_runtime) && dex)
            hr_dev = dex->lpVtbl->CreateDeviceEx(dex, g_adapter, D3DDEVTYPE_HAL, w,
                                                 D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp,
                                                 NULL, &ddev);
         if (SUCCEEDED(hr_dev) && ddev) {
            memset(&caps, 0, sizeof(caps));
            hr_caps = ddev->lpVtbl->GetDeviceCaps(ddev, &caps);
         }
      }
      printf("D9P-MPO adapter=%u test=mpo_d9ex runtime hr=0x%08lx device(FLIPEX) hr=0x%08lx caps hr=0x%08lx dev=%p\n",
             g_adapter, (unsigned long)hr_runtime, (unsigned long)hr_dev, (unsigned long)hr_caps, (void *)ddev);
      test_result(hr_dev == S_OK && ddev != NULL, "mpo_d9ex");
      if (ddev)
         ddev->lpVtbl->Release(ddev);
      if (dex)
         dex->lpVtbl->Release(dex);
      if (w)
         DestroyWindow(w);
   }

   if (dev93) {
      ctx93->lpVtbl->Release(ctx93);
      dev93->lpVtbl->Release(dev93);
   }
   if (dev11) {
      ctx11->lpVtbl->Release(ctx11);
      dev11->lpVtbl->Release(dev11);
   }
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -ropt：9_3 设备的上传与丢弃，以及 D3D9Ex 的单色卷积核与一位表面 ------------------------------------
 *
 * 测什么：功能等级 9_3 的 D3D11 设备经 10Level9 层把 ID3D11DeviceContext::UpdateSubresource 与
 * ID3D11DeviceContext1::DiscardResource 落到 D3D9 驱动接口的 UpdateSubresourceUP 与 Discard。被测侧是
 * 硬件适配器上只请求 9_3 的设备，参照侧是同一功能等级的 WARP 设备：两侧都应与期望图样一致，不一致的
 * 一侧单独打印首个坏像素。两项上传的期望值由本程序算出，不依赖另一侧的结果。
 *
 * 另在 D3D9Ex 设备上记录单色卷积核与一位格式的返回码：本驱动不报 D3DPTFILTERCAPS_CONVOLUTIONMONO，
 * 格式表里也没有 D3DFMT_A1，这几项只记录（计入 pass），不作判据。
 *
 * 画面：不显示窗口、不交帧。CreateDeviceEx 要的焦点窗口从不 ShowWindow；纹理与缓冲都是离屏资源。
 */
#define ROPT_TEX 64u            /* 图样边长：坐标落在 0..63，x^y 与坐标一起让每个像素的取值都不同 */
#define ROPT_PITCH 256u         /* 64 像素 × 4 字节；源数据与被测纹理同用这一个行距 */
#define ROPT_BOX_X 8u           /* ropt_update_box 的框（左上角与宽高） */
#define ROPT_BOX_Y 4u
#define ROPT_BOX_W 32u
#define ROPT_BOX_H 16u
#define ROPT_BUF_BYTES 4096u    /* ropt_update_buf 的缓冲长度 */
#define ROPT_BUF_LO 1024u       /* ropt_update_buf 的框（字节偏移，左闭右开） */
#define ROPT_BUF_HI 3072u

/* 与 D3D9 适配器同一块 GPU 的 DXGI 适配器。与 -share、-mpo 同一选法（先厂商号与设备号，再描述串），
   但输出前缀是本子命令的。找不到时写原因、回 NULL。 */
static IDXGIAdapter *
ropt_pick_adapter(const D3DADAPTER_IDENTIFIER9 *id9, char *desc, size_t descsz, const char **how, char *why,
                  size_t whysz)
{
   IDXGIFactory1 *f1 = NULL;
   IDXGIAdapter *found = NULL;
   IDXGIAdapter *by_name = NULL;
   HRESULT hr;

   desc[0] = 0;
   *how = "none";
   hr = CreateDXGIFactory1(&IID_IDXGIFactory1, (void **)&f1);
   if (FAILED(hr) || !f1) {
      snprintf(why, whysz, "CreateDXGIFactory1 hr=0x%08lx", (unsigned long)hr);
      return NULL;
   }
   for (UINT i = 0;; i++) {
      IDXGIAdapter *a = NULL;
      DXGI_ADAPTER_DESC d;
      char name[sizeof(d.Description)];

      if (f1->lpVtbl->EnumAdapters(f1, i, &a) != S_OK)
         break;
      memset(&d, 0, sizeof(d));
      a->lpVtbl->GetDesc(a, &d);
      snprintf(name, sizeof(name), "%ls", d.Description);
      printf("D9P-ROPT adapter=%u test=ropt_level dxgi_adapter[%u] vendor=0x%04x device=0x%04x desc=\"%s\"\n",
             g_adapter, i, d.VendorId, d.DeviceId, name);
      if (!found && d.VendorId == id9->VendorId && d.DeviceId == id9->DeviceId) {
         found = a;
         *how = "vendor+device";
      } else if (!by_name && _stricmp(name, id9->Description) == 0) {
         by_name = a;
      } else {
         a->lpVtbl->Release(a);
      }
   }
   if (!found && by_name) {
      found = by_name;
      by_name = NULL;
      *how = "description";
   }
   if (by_name)
      by_name->lpVtbl->Release(by_name);
   if (!found)
      snprintf(why, whysz, "no DXGI adapter with vendor=0x%04lx device=0x%04lx or desc=\"%s\" (the D3D9 adapter[%u])",
               (unsigned long)id9->VendorId, (unsigned long)id9->DeviceId, id9->Description, g_adapter);
   if (found) {
      DXGI_ADAPTER_DESC d;
      memset(&d, 0, sizeof(d));
      found->lpVtbl->GetDesc(found, &d);
      snprintf(desc, descsz, "%ls", d.Description);
   }
   f1->lpVtbl->Release(f1);
   return found;
}

/* 建一张 64x64 B8G8R8A8 的默认池纹理，绑定标志由调用方给（上传用 0，丢弃用 RENDER_TARGET）。
   失败时 hr 写返回码，回 NULL。 */
static ID3D11Texture2D *
ropt_make_tex(ID3D11Device *dev, UINT bind, HRESULT *hr)
{
   D3D11_TEXTURE2D_DESC d;
   ID3D11Texture2D *tex = NULL;

   memset(&d, 0, sizeof(d));
   d.Width = ROPT_TEX;
   d.Height = ROPT_TEX;
   d.MipLevels = 1;
   d.ArraySize = 1;
   d.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   d.SampleDesc.Count = 1;
   d.Usage = D3D11_USAGE_DEFAULT;
   d.BindFlags = bind;
   *hr = dev->lpVtbl->CreateTexture2D(dev, &d, NULL, &tex);
   if (FAILED(*hr) || !tex) {
      if (tex)
         tex->lpVtbl->Release(tex);
      return NULL;
   }
   return tex;
}

/* 把纹理拷进一张 STAGING 纹理并 Map 读。成功时回 1，*st 与 *mr 交给调用方（比对后 Unmap 与 Release）；
   失败时 *st 为 NULL，hr 写返回码。 */
static int
ropt_map_tex(ID3D11Device *dev, ID3D11DeviceContext *ctx, ID3D11Texture2D *tex, ID3D11Texture2D **st,
             D3D11_MAPPED_SUBRESOURCE *mr, HRESULT *hr)
{
   D3D11_TEXTURE2D_DESC d;

   *st = NULL;
   memset(&d, 0, sizeof(d));
   tex->lpVtbl->GetDesc(tex, &d);
   d.Usage = D3D11_USAGE_STAGING;
   d.BindFlags = 0;
   d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   d.MiscFlags = 0;
   *hr = dev->lpVtbl->CreateTexture2D(dev, &d, NULL, st);
   if (FAILED(*hr) || !*st) {
      if (*st)
         (*st)->lpVtbl->Release(*st);
      *st = NULL;
      return 0;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)*st, (ID3D11Resource *)tex);
   memset(mr, 0, sizeof(*mr));
   *hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)*st, 0, D3D11_MAP_READ, 0, mr);
   if (FAILED(*hr))
      return 0;
   return 1;
}

/* 核对整张 64x64 图：框内像素是 (x, y, x^y, 0xff)（R、G、B、A），框外全 0。内存字节序是 B、G、R、A。
   失败时把首个坏像素写进 bad（坐标、读回值与期望值）。 */
static int
ropt_check_tex(const D3D11_MAPPED_SUBRESOURCE *mr, unsigned int bx0, unsigned int by0, unsigned int bw,
               unsigned int bh, char *bad, size_t badsz)
{
   const unsigned char *img = (const unsigned char *)mr->pData;
   unsigned int x, y;

   bad[0] = 0;
   for (y = 0; y < ROPT_TEX; y++) {
      for (x = 0; x < ROPT_TEX; x++) {
         const unsigned char *p = img + (size_t)y * mr->RowPitch + (size_t)x * 4;
         const int inside = x >= bx0 && x < bx0 + bw && y >= by0 && y < by0 + bh;
         unsigned char want[4];

         if (inside) {
            want[0] = (unsigned char)(x ^ y); /* B */
            want[1] = (unsigned char)y;       /* G */
            want[2] = (unsigned char)x;       /* R */
            want[3] = 0xff;                   /* A */
         } else {
            want[0] = 0;
            want[1] = 0;
            want[2] = 0;
            want[3] = 0;
         }
         if (memcmp(p, want, 4) != 0) {
            snprintf(bad, badsz, "(x=%u,y=%u got=%02x%02x%02x%02x want=%02x%02x%02x%02x)", x, y, p[0], p[1],
                     p[2], p[3], want[0], want[1], want[2], want[3]);
            return 0;
         }
      }
   }
   return 1;
}

/* 核对整张 64x64 图是不是一种纯色（内存字节序）。失败时写首个坏像素。 */
static int
ropt_check_solid(const D3D11_MAPPED_SUBRESOURCE *mr, const unsigned char want[4], char *bad, size_t badsz)
{
   const unsigned char *img = (const unsigned char *)mr->pData;
   unsigned int x, y;

   bad[0] = 0;
   for (y = 0; y < ROPT_TEX; y++) {
      for (x = 0; x < ROPT_TEX; x++) {
         const unsigned char *p = img + (size_t)y * mr->RowPitch + (size_t)x * 4;

         if (memcmp(p, want, 4) != 0) {
            snprintf(bad, badsz, "(x=%u,y=%u got=%02x%02x%02x%02x want=%02x%02x%02x%02x)", x, y, p[0], p[1],
                     p[2], p[3], want[0], want[1], want[2], want[3]);
            return 0;
         }
      }
   }
   return 1;
}

/* 整面写入：64x64 纹理、行距 256、图样 (x, y, x^y, 0xff)。回 1 = 读回与图样逐字节相同。
   读回失败的步骤与返回码写在打印行的 bad= 之后，下同。 */
static int
ropt_update_full(ID3D11Device *dev, ID3D11DeviceContext *ctx, const char *side)
{
   unsigned char src[ROPT_PITCH * ROPT_TEX];
   ID3D11Texture2D *tex = NULL, *st = NULL;
   D3D11_MAPPED_SUBRESOURCE mr;
   HRESULT hr = S_OK, h = S_OK;
   char bad[192];
   unsigned int x, y;
   int ok = 0;

   for (y = 0; y < ROPT_TEX; y++) {
      for (x = 0; x < ROPT_TEX; x++) {
         unsigned char *p = src + (size_t)y * ROPT_PITCH + (size_t)x * 4;

         p[0] = (unsigned char)(x ^ y);
         p[1] = (unsigned char)y;
         p[2] = (unsigned char)x;
         p[3] = 0xff;
      }
   }
   bad[0] = 0;
   tex = ropt_make_tex(dev, 0, &hr);
   if (!tex) {
      snprintf(bad, sizeof(bad), "(no texture, hr=0x%08lx)", (unsigned long)hr);
   } else {
      ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)tex, 0, NULL, src, ROPT_PITCH, 0);
      if (ropt_map_tex(dev, ctx, tex, &st, &mr, &h)) {
         ok = ropt_check_tex(&mr, 0, 0, ROPT_TEX, ROPT_TEX, bad, sizeof(bad));
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st, 0);
      } else {
         hr = h;
         snprintf(bad, sizeof(bad), "(staging hr=0x%08lx)", (unsigned long)h);
      }
   }
   printf("D9P-ROPT adapter=%u test=ropt_update_full side=%s hr=0x%08lx pitch=%u src_bytes=%u readback=%s%s%s\n",
          g_adapter, side, (unsigned long)hr, ROPT_PITCH, ROPT_PITCH * ROPT_TEX, ok ? "match" : "mismatch",
          ok ? "" : " bad=", ok ? "" : bad);
   if (st)
      st->lpVtbl->Release(st);
   if (tex)
      tex->lpVtbl->Release(tex);
   return ok;
}

/* 带框写入：先整面写 0，再以框 (8,4)-(40,20) 写入 32x16 图样，行距仍是 256。源数据只有
   256 × 15 + 128 = 3968 字节会被读到（最后一行只用 32 像素的 128 字节）。回 1 = 框内图样、框外全 0。 */
static int
ropt_update_box(ID3D11Device *dev, ID3D11DeviceContext *ctx, const char *side)
{
   unsigned char src[ROPT_PITCH * ROPT_TEX];
   unsigned char zeros[ROPT_PITCH * ROPT_TEX];
   ID3D11Texture2D *tex = NULL, *st = NULL;
   D3D11_MAPPED_SUBRESOURCE mr;
   D3D11_BOX box;
   HRESULT hr = S_OK, h = S_OK;
   char bad[192];
   unsigned int dx, dy;
   int ok = 0;

   memset(src, 0, sizeof(src));
   for (dy = 0; dy < ROPT_BOX_H; dy++) {
      for (dx = 0; dx < ROPT_BOX_W; dx++) {
         unsigned char *p = src + (size_t)dy * ROPT_PITCH + (size_t)dx * 4;

         p[0] = (unsigned char)((ROPT_BOX_X + dx) ^ (ROPT_BOX_Y + dy));
         p[1] = (unsigned char)(ROPT_BOX_Y + dy);
         p[2] = (unsigned char)(ROPT_BOX_X + dx);
         p[3] = 0xff;
      }
   }
   memset(zeros, 0, sizeof(zeros));
   bad[0] = 0;
   tex = ropt_make_tex(dev, 0, &hr);
   if (!tex) {
      snprintf(bad, sizeof(bad), "(no texture, hr=0x%08lx)", (unsigned long)hr);
   } else {
      /* 先整面写 0：框外必须保持 0，带框写入若错写了整行这里就看得出来 */
      ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)tex, 0, NULL, zeros, ROPT_PITCH, 0);
      box.left = ROPT_BOX_X;
      box.top = ROPT_BOX_Y;
      box.front = 0;
      box.right = ROPT_BOX_X + ROPT_BOX_W;
      box.bottom = ROPT_BOX_Y + ROPT_BOX_H;
      box.back = 1;
      ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)tex, 0, &box, src, ROPT_PITCH, 0);
      if (ropt_map_tex(dev, ctx, tex, &st, &mr, &h)) {
         ok = ropt_check_tex(&mr, ROPT_BOX_X, ROPT_BOX_Y, ROPT_BOX_W, ROPT_BOX_H, bad, sizeof(bad));
         ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st, 0);
      } else {
         hr = h;
         snprintf(bad, sizeof(bad), "(staging hr=0x%08lx)", (unsigned long)h);
      }
   }
   printf("D9P-ROPT adapter=%u test=ropt_update_box side=%s hr=0x%08lx box=%u,%u-%u,%u pitch=%u src_bytes=%u "
          "readback=%s%s%s\n",
          g_adapter, side, (unsigned long)hr, ROPT_BOX_X, ROPT_BOX_Y, ROPT_BOX_X + ROPT_BOX_W,
          ROPT_BOX_Y + ROPT_BOX_H, ROPT_PITCH, ROPT_PITCH * (ROPT_BOX_H - 1) + ROPT_BOX_W * 4,
          ok ? "match" : "mismatch", ok ? "" : " bad=", ok ? "" : bad);
   if (st)
      st->lpVtbl->Release(st);
   if (tex)
      tex->lpVtbl->Release(tex);
   return ok;
}

/* 缓冲的带框写入：4096 字节默认顶点缓冲先整段写 0，再以框 [1024, 3072) 写入 2048 字节图样，读回核对
   区间内外。回 1 = 区间内是图样、区间外全 0。 */
static int
ropt_update_buf(ID3D11Device *dev, ID3D11DeviceContext *ctx, const char *side)
{
   unsigned char src[ROPT_BUF_HI - ROPT_BUF_LO];
   unsigned char zeros[ROPT_BUF_BYTES];
   D3D11_BUFFER_DESC bd;
   D3D11_BOX box;
   D3D11_MAPPED_SUBRESOURCE mr;
   ID3D11Buffer *buf = NULL, *st = NULL;
   HRESULT hr = S_OK;
   char bad[192];
   unsigned int i;
   int ok = 0;

   for (i = 0; i < (unsigned int)sizeof(src); i++)
      src[i] = (unsigned char)((i * 37u + 11u) & 0xffu);
   memset(zeros, 0, sizeof(zeros));
   bad[0] = 0;
   memset(&bd, 0, sizeof(bd));
   bd.ByteWidth = ROPT_BUF_BYTES;
   bd.Usage = D3D11_USAGE_DEFAULT;
   bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
   hr = dev->lpVtbl->CreateBuffer(dev, &bd, NULL, &buf);
   if (FAILED(hr) || !buf) {
      snprintf(bad, sizeof(bad), "(no vertex buffer, hr=0x%08lx)", (unsigned long)hr);
      goto out;
   }
   ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)buf, 0, NULL, zeros, 0, 0);
   box.left = ROPT_BUF_LO;
   box.top = 0;
   box.front = 0;
   box.right = ROPT_BUF_HI;
   box.bottom = 1;
   box.back = 1;
   ctx->lpVtbl->UpdateSubresource(ctx, (ID3D11Resource *)buf, 0, &box, src, 0, 0);
   bd.Usage = D3D11_USAGE_STAGING;
   bd.BindFlags = 0;
   bd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
   hr = dev->lpVtbl->CreateBuffer(dev, &bd, NULL, &st);
   if (FAILED(hr) || !st) {
      snprintf(bad, sizeof(bad), "(no staging buffer, hr=0x%08lx)", (unsigned long)hr);
      goto out;
   }
   ctx->lpVtbl->CopyResource(ctx, (ID3D11Resource *)st, (ID3D11Resource *)buf);
   memset(&mr, 0, sizeof(mr));
   hr = ctx->lpVtbl->Map(ctx, (ID3D11Resource *)st, 0, D3D11_MAP_READ, 0, &mr);
   if (FAILED(hr)) {
      snprintf(bad, sizeof(bad), "(staging map hr=0x%08lx)", (unsigned long)hr);
      goto out;
   }
   ok = 1;
   for (i = 0; i < ROPT_BUF_BYTES; i++) {
      const unsigned char *p = (const unsigned char *)mr.pData;
      const unsigned char want = (i >= ROPT_BUF_LO && i < ROPT_BUF_HI) ? src[i - ROPT_BUF_LO] : 0;

      if (p[i] != want) {
         snprintf(bad, sizeof(bad), "(offset=%u got=%02x want=%02x)", i, p[i], want);
         ok = 0;
         break;
      }
   }
   ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st, 0);
out:
   printf("D9P-ROPT adapter=%u test=ropt_update_buf side=%s hr=0x%08lx box=%u..%u src_bytes=%u readback=%s%s%s\n",
          g_adapter, side, (unsigned long)hr, ROPT_BUF_LO, ROPT_BUF_HI, (unsigned int)sizeof(src),
          ok ? "match" : "mismatch", ok ? "" : " bad=", ok ? "" : bad);
   if (st)
      st->lpVtbl->Release(st);
   if (buf)
      buf->lpVtbl->Release(buf);
   return ok;
}

/* 丢弃：64x64 渲染目标先清成绿，DiscardResource，再清成蓝，读回必须全蓝、设备没有移除。丢弃之后的内容
   规格上是未定义的，所以不判丢弃后、再清之前的那一次内容。回 1 = 全蓝且 GetDeviceRemovedReason 为 0。 */
static int
ropt_discard(ID3D11Device *dev, ID3D11DeviceContext *ctx, const char *side)
{
   static const float green[4] = { 0.0f, 1.0f, 0.0f, 1.0f };
   static const float blue[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
   static const unsigned char want_blue[4] = { 0xff, 0x00, 0x00, 0xff }; /* B、G、R、A */
   ID3D11Texture2D *rt = NULL, *st = NULL;
   ID3D11RenderTargetView *rtv = NULL;
   ID3D11DeviceContext1 *ctx1 = NULL;
   D3D11_RENDER_TARGET_VIEW_DESC rv;
   D3D11_MAPPED_SUBRESOURCE mr;
   HRESULT hr = S_OK, h = S_OK, hq = E_NOINTERFACE, removed = E_FAIL;
   char bad[192];
   int ok = 0;

   bad[0] = 0;
   rt = ropt_make_tex(dev, D3D11_BIND_RENDER_TARGET, &hr);
   if (!rt) {
      snprintf(bad, sizeof(bad), "(no render target, hr=0x%08lx)", (unsigned long)hr);
      goto out;
   }
   memset(&rv, 0, sizeof(rv));
   rv.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
   rv.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
   hr = dev->lpVtbl->CreateRenderTargetView(dev, (ID3D11Resource *)rt, &rv, &rtv);
   if (FAILED(hr) || !rtv) {
      snprintf(bad, sizeof(bad), "(no render target view, hr=0x%08lx)", (unsigned long)hr);
      goto out;
   }
   /* 9_3 设备上 ID3D11DeviceContext1 由运行时提供；取不到就判 FAIL 并把返回码写在 context1= 之后 */
   hq = ctx->lpVtbl->QueryInterface(ctx, &IID_ID3D11DeviceContext1, (void **)&ctx1);
   if (FAILED(hq) || !ctx1) {
      snprintf(bad, sizeof(bad), "(no ID3D11DeviceContext1, hr=0x%08lx)", (unsigned long)hq);
      goto out;
   }
   ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, green);
   ctx1->lpVtbl->DiscardResource(ctx1, (ID3D11Resource *)rt);
   ctx->lpVtbl->ClearRenderTargetView(ctx, rtv, blue);
   if (ropt_map_tex(dev, ctx, rt, &st, &mr, &h)) {
      ok = ropt_check_solid(&mr, want_blue, bad, sizeof(bad));
      ctx->lpVtbl->Unmap(ctx, (ID3D11Resource *)st, 0);
   } else {
      hr = h;
      snprintf(bad, sizeof(bad), "(staging hr=0x%08lx)", (unsigned long)h);
   }
   removed = dev->lpVtbl->GetDeviceRemovedReason(dev);
   if (removed != S_OK) {
      ok = 0;
      snprintf(bad, sizeof(bad), "(device removed, reason=0x%08lx)", (unsigned long)removed);
   }
out:
   printf("D9P-ROPT adapter=%u test=ropt_discard side=%s hr=0x%08lx context1=0x%08lx removed=0x%08lx "
          "readback=%s%s%s\n",
          g_adapter, side, (unsigned long)hr, (unsigned long)hq, (unsigned long)removed, ok ? "match" : "mismatch",
          ok ? "" : " bad=", ok ? "" : bad);
   if (st)
      st->lpVtbl->Release(st);
   if (rtv)
      rtv->lpVtbl->Release(rtv);
   if (ctx1)
      ctx1->lpVtbl->Release(ctx1);
   if (rt)
      rt->lpVtbl->Release(rt);
   return ok;
}

/* D3D9Ex 的单色卷积核与一位表面：只记录返回码，不作为判据。一位纹理创建失败时在行末写
   SKIP-NOTE reason=a1_not_creatable；ComposeRects 因此没调时 compose 一栏写 not-run。 */
static void
ropt_conv(IDirect3D9Ex *d9)
{
   HWND w = make_focus_window();
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DTexture9 *tsrc = NULL, *tdst = NULL;
   IDirect3DSurface9 *ssrc = NULL, *sdst = NULL;
   IDirect3DVertexBuffer9 *vb_src = NULL, *vb_dst = NULL;
   D3DPRESENT_PARAMETERS pp;
   D3DCAPS9 caps;
   HRESULT hr_dev = E_FAIL, hr_caps = E_FAIL, hr_check = E_FAIL, hr_c1 = E_FAIL, hr_c7 = E_FAIL;
   HRESULT hr_tex = E_FAIL, hr_comp = E_FAIL, hr_tcl = E_FAIL;
   unsigned int convmono = 0;
   int comp_ran = 0, comp_failed = 0;
   const char *note = "";

   if (!w) {
      note = " reason=no-focus-window";
   } else {
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
      pp.BackBufferCount = 1;
      pp.BackBufferFormat = D3DFMT_X8R8G8B8;
      pp.hDeviceWindow = w;
      hr_dev = d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                          D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp,
                                          NULL, &dev);
      /* 用法位取 0：只问这个格式能不能建纹理，不问能不能当渲染目标或做过滤 */
      hr_check = d9->lpVtbl->CheckDeviceFormat(d9, g_adapter, D3DDEVTYPE_HAL, D3DFMT_X8R8G8B8, 0,
                                              D3DRTYPE_TEXTURE, D3DFMT_A1);
   }
   if (SUCCEEDED(hr_dev) && dev) {
      memset(&caps, 0, sizeof(caps));
      hr_caps = dev->lpVtbl->GetDeviceCaps(dev, &caps);
      convmono = (caps.TextureFilterCaps & D3DPTFILTERCAPS_CONVOLUTIONMONO) ? 1u : 0u;
      /* 两个权重参数按文档必须为 NULL，权重取默认值 */
      hr_c1 = dev->lpVtbl->SetConvolutionMonoKernel(dev, 1, 1, NULL, NULL);
      hr_c7 = dev->lpVtbl->SetConvolutionMonoKernel(dev, 7, 7, NULL, NULL);
      hr_tex = dev->lpVtbl->CreateTexture(dev, 64, 64, 1, 0, D3DFMT_A1, D3DPOOL_DEFAULT, &tdst, NULL);
      if (SUCCEEDED(hr_tex) && tdst) {
         /* 源表面必须带 D3DUSAGE_TEXTAPI；目的表面是上面那张不带用法位的纹理 */
         HRESULT hs = dev->lpVtbl->CreateTexture(dev, 64, 64, 1, (DWORD)D3DUSAGE_TEXTAPI, D3DFMT_A1,
                                                 D3DPOOL_DEFAULT, &tsrc, NULL);

         if (FAILED(hs) || !tsrc) {
            note = " reason=a1_textapi_not_creatable";
            hr_comp = hs;
            comp_failed = 1;
         } else if (FAILED(hs = tsrc->lpVtbl->GetSurfaceLevel(tsrc, 0, &ssrc)) ||
                    FAILED(hs = tdst->lpVtbl->GetSurfaceLevel(tdst, 0, &sdst))) {
            note = " reason=a1_surface_failed";
            hr_comp = hs;
            comp_failed = 1;
         } else if (FAILED(hs = dev->lpVtbl->CreateVertexBuffer(dev, (UINT)sizeof(D3DCOMPOSERECTDESC),
                                                                (DWORD)D3DUSAGE_TEXTAPI, 0, D3DPOOL_DEFAULT, &vb_src,
                                                                NULL)) ||
                    FAILED(hs = dev->lpVtbl->CreateVertexBuffer(dev, (UINT)sizeof(D3DCOMPOSERECTDESTINATION),
                                                                (DWORD)D3DUSAGE_TEXTAPI, 0, D3DPOOL_DEFAULT, &vb_dst,
                                                                NULL))) {
            note = " reason=textapi_vertex_buffer_failed";
            hr_comp = hs;
            comp_failed = 1;
         } else {
            D3DCOMPOSERECTDESC sr;
            D3DCOMPOSERECTDESTINATION sd;
            void *lock_src = NULL, *lock_dst = NULL;

            sr.X = 0;
            sr.Y = 0;
            sr.Width = 16;
            sr.Height = 16;
            sd.SrcRectIndex = 0;
            sd.Reserved = 0;
            sd.X = 0;
            sd.Y = 0;
            hs = vb_src->lpVtbl->Lock(vb_src, 0, 0, &lock_src, 0);
            if (SUCCEEDED(hs)) {
               memcpy(lock_src, &sr, sizeof(sr));
               vb_src->lpVtbl->Unlock(vb_src);
               hs = vb_dst->lpVtbl->Lock(vb_dst, 0, 0, &lock_dst, 0);
            }
            if (SUCCEEDED(hs)) {
               memcpy(lock_dst, &sd, sizeof(sd));
               vb_dst->lpVtbl->Unlock(vb_dst);
               hr_comp = dev->lpVtbl->ComposeRects(dev, ssrc, sdst, vb_src, 1, vb_dst, D3DCOMPOSERECTS_COPY, 0, 0);
               comp_ran = 1;
            } else {
               note = " reason=textapi_vertex_buffer_lock_failed";
               hr_comp = hs;
               comp_failed = 1;
            }
         }
      } else {
         note = " SKIP-NOTE reason=a1_not_creatable";
      }
      /* 前面的失败在 D3D9Ex 上由运行时记成设备错误；不交帧，所以这里只记录它的返回码 */
      hr_tcl = dev->lpVtbl->TestCooperativeLevel(dev);
   }
   printf("D9P-ROPT adapter=%u test=ropt_conv device hr=0x%08lx caps hr=0x%08lx convmono=%u check_a1=0x%08lx "
          "conv_1x1=0x%08lx conv_7x7=0x%08lx create_a1=0x%08lx compose=",
          g_adapter, (unsigned long)hr_dev, (unsigned long)hr_caps, convmono, (unsigned long)hr_check,
          (unsigned long)hr_c1, (unsigned long)hr_c7, (unsigned long)hr_tex);
   if (comp_ran || comp_failed)
      printf("0x%08lx", (unsigned long)hr_comp);
   else
      printf("not-run");
   printf(" tcl=0x%08lx%s%s\n", (unsigned long)hr_tcl, hr_tcl == E_FAIL ? "(not-run)" : "", note);
   if (vb_src)
      vb_src->lpVtbl->Release(vb_src);
   if (vb_dst)
      vb_dst->lpVtbl->Release(vb_dst);
   if (ssrc)
      ssrc->lpVtbl->Release(ssrc);
   if (sdst)
      sdst->lpVtbl->Release(sdst);
   if (tsrc)
      tsrc->lpVtbl->Release(tsrc);
   if (tdst)
      tdst->lpVtbl->Release(tdst);
   if (dev)
      dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
}

/* -ropt 的入口：建两个 9_3 设备（硬件与 WARP），四项上传与丢弃逐项对照，再记录 D3D9Ex 的卷积核与
   一位表面。被测侧建不出时四项记 SKIP reason=no_9_3_device；参照侧建不出时记 SKIP
   reason=no_warp_9_3_device。 */
static void
run_ropt(IDirect3D9Ex *d9)
{
   static const D3D_FEATURE_LEVEL levels93[1] = { D3D_FEATURE_LEVEL_9_3 };
   static const struct {
      const char *name;
      int (*fn)(ID3D11Device *dev, ID3D11DeviceContext *ctx, const char *side);
   } items[4] = {
      { "ropt_update_full", ropt_update_full },
      { "ropt_update_box", ropt_update_box },
      { "ropt_update_buf", ropt_update_buf },
      { "ropt_discard", ropt_discard },
   };
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   D3DADAPTER_IDENTIFIER9 id9;
   IDXGIAdapter *ad = NULL;
   ID3D11Device *dev93 = NULL, *devwarp = NULL;
   ID3D11DeviceContext *ctx93 = NULL, *ctxwarp = NULL;
   D3D_FEATURE_LEVEL fl93 = (D3D_FEATURE_LEVEL)0, flwarp = (D3D_FEATURE_LEVEL)0;
   HRESULT hr93 = E_FAIL, hrwarp = E_FAIL, hr;
   char desc[160], why[256];
   const char *how = "none";
   int made93 = 0, madewarp = 0;

   g_step = "ropt_adapter";
   if (n == 0) {
      printf("D9P-ROPT test=ropt_level reason=no-adapter\n");
      for (unsigned int i = 0; i < 4; i++)
         test_skip_reason(items[i].name, "no-adapter");
      test_skip_reason("ropt_conv", "no-adapter");
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }

   memset(&id9, 0, sizeof(id9));
   g_step = "ropt_adapter_ident";
   hr = d9->lpVtbl->GetAdapterIdentifier(d9, g_adapter, 0, &id9);
   printf("D9P-ROPT adapter=%u test=ropt_level d3d9_ident hr=0x%08lx vendor=0x%04lx device=0x%04lx desc=\"%s\"\n",
          g_adapter, (unsigned long)hr, (unsigned long)id9.VendorId, (unsigned long)id9.DeviceId,
          SUCCEEDED(hr) ? id9.Description : "?");

   desc[0] = 0;
   ad = ropt_pick_adapter(&id9, desc, sizeof(desc), &how, why, sizeof(why));
   if (!ad)
      printf("D9P-ROPT adapter=%u test=ropt_level no_dxgi_adapter reason=%s\n", g_adapter, why);
   else
      printf("D9P-ROPT adapter=%u test=ropt_level dxgi_match=%s desc=\"%s\"\n", g_adapter, how, desc);

   /* 被测侧：硬件适配器上只请求 9_3；参照侧：同等级的 WARP 设备，不需要任何 GPU 厂商驱动 */
   g_step = "ropt_level";
   made93 = ad ? mpo_make_device(ad, levels93, 1, &dev93, &ctx93, &fl93, &hr93) : 0;
   if (sh_load_d3d11()) {
      hrwarp = g_d3d11_create(NULL, D3D_DRIVER_TYPE_WARP, NULL, 0, levels93, 1, D3D11_SDK_VERSION, &devwarp,
                              &flwarp, &ctxwarp);
      if (SUCCEEDED(hrwarp) && devwarp && ctxwarp) {
         madewarp = 1;
      } else {
         if (devwarp)
            devwarp->lpVtbl->Release(devwarp);
         if (ctxwarp)
            ctxwarp->lpVtbl->Release(ctxwarp);
         devwarp = NULL;
         ctxwarp = NULL;
      }
   }
   printf("D9P-ROPT adapter=%u test=ropt_level side=9_3 hr=0x%08lx fl=0x%x dev=%p ctx=%p%s\n", g_adapter,
          (unsigned long)hr93, (unsigned)fl93, (void *)dev93, (void *)ctx93,
          made93 < 0 ? " reason=d3d11-export-missing" : "");
   printf("D9P-ROPT adapter=%u test=ropt_level side=warp hr=0x%08lx fl=0x%x dev=%p ctx=%p%s\n", g_adapter,
          (unsigned long)hrwarp, (unsigned)flwarp, (void *)devwarp, (void *)ctxwarp,
          hrwarp == E_FAIL ? " reason=d3d11-export-missing" : "");
   if (ad)
      ad->lpVtbl->Release(ad);

   /* 四项：两侧各做一遍，都与期望相同才通过。SKIP 只用于设备建不出来的环境 */
   for (unsigned int i = 0; i < 4; i++) {
      g_step = items[i].name;
      if (!made93) {
         printf("D9P-ROPT adapter=%u test=%s reason=no_9_3_device\n", g_adapter, items[i].name);
         test_skip_reason(items[i].name, "no_9_3_device");
      } else if (!madewarp) {
         printf("D9P-ROPT adapter=%u test=%s reason=no_warp_9_3_device hr=0x%08lx\n", g_adapter, items[i].name,
                (unsigned long)hrwarp);
         test_skip_reason(items[i].name, "no_warp_9_3_device");
      } else {
         const int ok93 = items[i].fn(dev93, ctx93, "9_3");
         const int okwarp = items[i].fn(devwarp, ctxwarp, "warp");

         test_result(ok93 && okwarp, items[i].name);
      }
   }

   /* D3D9Ex 的卷积核与一位表面：只记录，计入 pass */
   g_step = "ropt_conv";
   ropt_conv(d9);
   test_result(1, "ropt_conv");

   if (dev93) {
      ctx93->lpVtbl->Release(ctx93);
      dev93->lpVtbl->Release(dev93);
   }
   if (devwarp) {
      ctxwarp->lpVtbl->Release(ctxwarp);
      devwarp->lpVtbl->Release(devwarp);
   }
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -fs：全屏独占、换 1280×720 再换回、最小化还原后 Reset 与重建、Gamma -------------------
 *
 * 画面与安全（规则见 docs/testing/display-safety.md）：
 *   1. 进全屏之前窗口类背景刷就是中灰，DWM cloak 之后才显示，没有白底。
 *   2. 全屏期间同一时刻只有一种颜色：中灰（128,128,128），不逐帧变化、没有第二种颜色。
 *   3. 全程显示模式切换 5 次：进全屏、换 1280×720、换回、最小化还原后的 ResetEx、退出；
 *      每两次之间至少 3 秒（FS_SWITCH_MS）。最小化后桌面露出 3 秒以上再还原。
 *   4. Gamma 设一次（系数 0.90、整屏短暂轻微变暗）再还原，两次之间 3 秒；不改注册表。
 *   不要把这些时间改短，也不要加每帧变化：会违反防闪烁规则。
 */
#define FS_SWITCH_MS 3000u /* 两次整屏变化（模式切换、最小化、Gamma）之间的最小间隔 */
#define FS_POLL_MS 5000u   /* 等设备回到可 Reset 状态的上限 */
#define FS_720_W 1280u
#define FS_720_H 720u
#define FS_BG 0x00808080ul /* 中灰：全屏期间唯一的画面颜色，窗口类背景刷同值 */
#define FS_GAMMA_PCT 90    /* Gamma 只改到 0.90：整屏轻微变暗，符合防闪烁规则 */
#define FS_GAMMA_TOL 512   /* 斜坡每项 16 位，8 位量化误差不超过 256，留一倍余量 */

/* DWM cloak（display-safety.md 的"新窗口出现时不出白底"）：显示前隐身，等背景刷擦完再取消。
   dwmapi.dll 动态取，不改链接库（与 dwm_settle 同一做法）。 */
static void
cloak_window(HWND w, int on)
{
   static HRESULT(WINAPI * set_attr)(HWND, DWORD, LPCVOID, DWORD);
   static int tried;
   BOOL v = on ? TRUE : FALSE;
   if (!tried) {
      HMODULE m = LoadLibraryA("dwmapi.dll");
      tried = 1;
      if (m)
         set_attr = (HRESULT(WINAPI *)(HWND, DWORD, LPCVOID, DWORD))(void *)(uintptr_t)GetProcAddress(
            m, "DwmSetWindowAttribute");
   }
   if (set_attr)
      set_attr(w, 13 /* DWMWA_CLOAK */, &v, sizeof(v));
}

/* 全屏窗口：WS_POPUP、铺满当前桌面模式，类背景刷是中灰（出现即与第一帧同色） */
static HWND
make_fs_window(UINT wd, UINT ht)
{
   WNDCLASSA wc;
   HWND w;
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = clear_wndproc;
   wc.hInstance = GetModuleHandleA(NULL);
   wc.hbrBackground = CreateSolidBrush(RGB(128, 128, 128));
   wc.lpszClassName = "gpu-win d3d9probe fs window";
   RegisterClassA(&wc); /* 重复注册失败没有关系：同名类已存在，CreateWindowExA 仍用它 */
   w = CreateWindowExA(WS_EX_TOPMOST, wc.lpszClassName, "d3d9probe -fs", WS_POPUP, 0, 0, (int)wd, (int)ht, NULL,
                       NULL, wc.hInstance, NULL);
   if (w) {
      cloak_window(w, 1);
      ShowWindow(w, SW_SHOW);
      UpdateWindow(w);
      GdiFlush();
      dwm_settle();
      cloak_window(w, 0);
   }
   return w;
}

/* 清成中灰、Present。返回 Present 的返回码；前一步失败时带它的返回码往下走（同 -clear 的写法）。 */
static HRESULT
fs_frame_gray(IDirect3DDevice9Ex *dev, const char *tag)
{
   HRESULT h1 = dev->lpVtbl->BeginScene(dev);
   HRESULT h2 = SUCCEEDED(h1)
                   ? dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(128, 128, 128), 1.0f, 0)
                   : h1;
   HRESULT h3 = SUCCEEDED(h2) ? dev->lpVtbl->EndScene(dev) : h2;
   HRESULT h4 = SUCCEEDED(h3) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : h3;
   printf("  fs: %s BeginScene/Clear/EndScene/Present hr=0x%08lx/0x%08lx/0x%08lx/0x%08lx color=0x%08lx\n", tag,
          (unsigned long)h1, (unsigned long)h2, (unsigned long)h3, (unsigned long)h4, (unsigned long)FS_BG);
   return h4;
}

/* 读回当前后备缓冲的中心与左上角内 (8,8) 两点的颜色。坐标按实际尺寸算，1280×720 也适用。
   返回 1 = 两点都是中灰；尺寸经 out_w/out_h 带回，调用方核对模式有没有真的换到。 */
static int
fs_read_gray(IDirect3DDevice9Ex *dev, const char *tag, UINT *out_w, UINT *out_h, HRESULT *last_hr)
{
   IDirect3DSurface9 *rt = NULL;
   D3DSURFACE_DESC d;
   st_pt pts[2];
   unsigned long got[2] = { 0, 0 };
   HRESULT h;
   int ok;

   *last_hr = E_FAIL;
   *out_w = 0;
   *out_h = 0;
   h = dev->lpVtbl->GetRenderTarget(dev, 0, &rt);
   if (FAILED(h) || !rt) {
      printf("  fs: %s readback GetRenderTarget hr=0x%08lx\n", tag, (unsigned long)h);
      return 0;
   }
   memset(&d, 0, sizeof(d));
   h = rt->lpVtbl->GetDesc(rt, &d);
   if (FAILED(h)) {
      printf("  fs: %s readback GetDesc hr=0x%08lx\n", tag, (unsigned long)h);
      rt->lpVtbl->Release(rt);
      return 0;
   }
   *out_w = d.Width;
   *out_h = d.Height;
   pts[0].x = (int)(d.Width / 2);
   pts[0].y = (int)(d.Height / 2);
   pts[0].want = FS_BG;
   pts[1].x = TRI_CORNER_X;
   pts[1].y = TRI_CORNER_Y;
   pts[1].want = FS_BG;
   ok = st_read_surface_points(dev, rt, pts, 2, got, last_hr);
   printf("  fs: %s readback %lux%lu format=0x%08lx center=(%d,%d) got=0x%08lx corner=(%d,%d) got=0x%08lx "
          "want=0x%08lx match=%s\n",
          tag, (unsigned long)d.Width, (unsigned long)d.Height, (unsigned long)d.Format, pts[0].x, pts[0].y, got[0],
          pts[1].x, pts[1].y, got[1], (unsigned long)FS_BG, ok ? "yes" : "no");
   if (!ok)
      printf("  fs: %s readback API failure hr=0x%08lx\n", tag, (unsigned long)*last_hr);
   rt->lpVtbl->Release(rt);
   return ok && got[0] == FS_BG && got[1] == FS_BG;
}

/* 两条 gamma 斜坡三个通道的最大差（16 位取值） */
static int
gamma_max_diff(const D3DGAMMARAMP *a, const D3DGAMMARAMP *b)
{
   int best = 0, i;
   for (i = 0; i < 256; i++) {
      int d = abs((int)a->red[i] - (int)b->red[i]);
      if (d > best)
         best = d;
      d = abs((int)a->green[i] - (int)b->green[i]);
      if (d > best)
         best = d;
      d = abs((int)a->blue[i] - (int)b->blue[i]);
      if (d > best)
         best = d;
   }
   return best;
}

/* -fs 前置没过：fs_present 起的各项全部 SKIP（fs_window 单独记） */
static void
fs_skip_rest(void)
{
   test_skip("fs_present");
   test_skip("fs_read1");
   test_skip("fs_mode720");
   test_skip("fs_read2");
   test_skip("fs_modeback");
   test_skip("fs_read3");
   test_skip("fs_reset");
   test_skip("fs_rebuild");
   test_skip("fs_gamma");
   test_skip("fs_exit");
}

static void
run_fs(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   D3DDISPLAYMODE dm, after;
   D3DDISPLAYMODE dm720 = { 0, 0, 0, 0 }, dmfs;
   D3DDISPLAYMODEEX dmex, dmex720;
   D3DPRESENT_PARAMETERS pp, pp720;
   D3DGAMMARAMP ramp0, ramp_set, ramp_got;
   D3DFORMAT fmt;
   HRESULT hr = E_FAIL, last = E_FAIL;
   UINT mode_count = 0, w1 = 0, h1 = 0, w2 = 0, h2 = 0, w3 = 0, h3 = 0, w4 = 0, h4 = 0;
   int listed720 = 0, gamma_set = 0;

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("fs_window");
      fs_skip_rest();
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  fs: %u adapters, running on adapter %u only\n", n, g_adapter);

   /* 当前桌面模式：全屏就按它进，退出后按它核对有没有还原 */
   g_step = "fs_displaymode";
   memset(&dm, 0, sizeof(dm));
   hr = d9->lpVtbl->GetAdapterDisplayMode(d9, g_adapter, &dm);
   printf("  fs: GetAdapterDisplayMode hr=0x%08lx", (unsigned long)hr);
   if (SUCCEEDED(hr))
      printf(" %ux%u fmt=0x%08lx refresh=%u", dm.Width, dm.Height, (unsigned long)dm.Format, dm.RefreshRate);
   printf("\n");

   g_step = "fs_window";
   if (FAILED(hr) || dm.Width == 0 || dm.Height == 0) {
      printf("ERROR: -fs needs a valid adapter display mode (hr=0x%08lx)\n", (unsigned long)hr);
      test_hr(0, "fs_window", hr);
      fs_skip_rest();
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 模式表：桌面是 16 位格式时先找同尺寸的 X8R8G8B8 模式（内核扫描只收 A8R8G8B8/X8R8G8B8
      两档，docs/d3d9/present/fullscreen/README.md），再在最终格式的模式表里找 1280×720
      （记录，换模式仍照试）。两处都把命中的 D3DDISPLAYMODE 整份带回：全屏建设备与换模式
      都要交给运行时一份与 pp 一致的 D3DDISPLAYMODEEX。 */
   fmt = dm.Format;
   dmfs = dm; /* 全屏模式描述的缺省来源：当前桌面模式；换格式时被同尺寸的枚举项覆盖 */
   mode_count = d9->lpVtbl->GetAdapterModeCount(d9, g_adapter, dm.Format);
   if (fmt != D3DFMT_X8R8G8B8 && fmt != D3DFMT_A8R8G8B8) {
      UINT c8 = d9->lpVtbl->GetAdapterModeCount(d9, g_adapter, D3DFMT_X8R8G8B8);
      for (UINT i = 0; i < c8; i++) {
         D3DDISPLAYMODE m;
         memset(&m, 0, sizeof(m));
         if (SUCCEEDED(d9->lpVtbl->EnumAdapterModes(d9, g_adapter, D3DFMT_X8R8G8B8, i, &m)) && m.Width == dm.Width &&
             m.Height == dm.Height) {
            fmt = D3DFMT_X8R8G8B8;
            dmfs = m;
            break;
         }
      }
   }
   {
      UINT c = d9->lpVtbl->GetAdapterModeCount(d9, g_adapter, fmt);
      for (UINT i = 0; i < c; i++) {
         D3DDISPLAYMODE m;
         memset(&m, 0, sizeof(m));
         if (SUCCEEDED(d9->lpVtbl->EnumAdapterModes(d9, g_adapter, fmt, i, &m))) {
            if (m.Width == FS_720_W && m.Height == FS_720_H) {
               listed720 = 1;
               dm720 = m;
            }
            if (fmt != dm.Format && m.Width == dm.Width && m.Height == dm.Height)
               dmfs = m; /* 已换格式：取同尺寸的枚举项当全屏模式描述 */
         }
      }
   }
   printf("  fs: display %ux%u fmt=0x%08lx; modes=%u 1280x720_listed=%s; backbuffer fmt=0x%08lx\n", dm.Width,
          dm.Height, (unsigned long)dm.Format, mode_count, listed720 ? "yes" : "no", (unsigned long)fmt);

   hr = d9->lpVtbl->CheckDeviceType(d9, g_adapter, D3DDEVTYPE_HAL, fmt, fmt, FALSE);
   printf("  fs: CheckDeviceType(HAL, fullscreen, fmt=0x%08lx) hr=0x%08lx\n", (unsigned long)fmt,
          (unsigned long)hr);

   w = make_fs_window(dm.Width, dm.Height);
   if (!w)
      printf("ERROR: CreateWindowExA for the fullscreen window failed gle=%lu\n", (unsigned long)GetLastError());

   /* 全屏建设备必须交给运行时一份 D3DDISPLAYMODEEX：D3D9Ex 运行时的参数校验在 Windowed=FALSE
      且 pFullscreenDisplayMode=NULL 时直接回 D3DERR_INVALIDCALL，不进驱动的建设备入口（校验串
      "pFullscreenDisplayMode may not be NULL when not choosing Windowed mode"，依据见
      docs/d3d9/present/fullscreen/README.md 的"建设备参数的运行时校验"）。宽、高、格式与刷新率
      必须与 pp 一致，两处刷新率经运行时同一换算后比较，因此都写 dmex.RefreshRate。 */
   memset(&dmex, 0, sizeof(dmex));
   dmex.Size = sizeof(dmex);
   dmex.Width = dmfs.Width;
   dmex.Height = dmfs.Height;
   dmex.RefreshRate = dmfs.RefreshRate;
   dmex.Format = fmt;
   dmex.ScanLineOrdering = D3DSCANLINEORDERING_PROGRESSIVE;

   memset(&pp, 0, sizeof(pp));
   pp.BackBufferWidth = dm.Width;
   pp.BackBufferHeight = dm.Height;
   pp.BackBufferFormat = fmt;
   pp.BackBufferCount = 1;
   pp.SwapEffect = D3DSWAPEFFECT_COPY; /* Present 之后后备缓冲内容保留，读回才有定义（-clear 同口径） */
   pp.hDeviceWindow = w;
   pp.Windowed = FALSE;
   pp.FullScreen_RefreshRateInHz = dmex.RefreshRate;
   pp.PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;
   hr = w ? d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                       D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, &dmex,
                                       &dev)
          : E_HANDLE;
   printf("  fs: CreateDeviceEx(HAL, fullscreen %ux%u@%u fmt=0x%08lx) hr=0x%08lx dev=%p (display switch 1: enter)\n",
          dm.Width, dm.Height, dmex.RefreshRate, (unsigned long)fmt, (unsigned long)hr, (void *)dev);
   test_hr(SUCCEEDED(hr) && dev, "fs_window", hr);
   if (!dev) {
      fs_skip_rest();
      if (w) {
         ShowWindow(w, SW_HIDE);
         DestroyWindow(w);
      }
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 第 1 幅：清成中灰、呈现，保持 3 秒后读回（全屏期间屏幕只有这一种颜色） */
   g_step = "fs_present";
   hr = fs_frame_gray(dev, "frame1");
   test_hr(SUCCEEDED(hr), "fs_present", hr);
   pump_for_ms(FS_SWITCH_MS);
   g_step = "fs_read1";
   {
      int ok = fs_read_gray(dev, "frame1", &w1, &h1, &last);
      test_result(ok && w1 == dm.Width && h1 == dm.Height, "fs_read1");
   }

   /* 第 2 次切换：换到 1280×720（上一次切换已隔 3 秒）。D3D9Ex 设备换显示模式要用 ResetEx
      并交一份与新几何一致的 D3DDISPLAYMODEEX；模式没列出时按"刷新率交 0、运行时取缺省"
      作为最后的处理，宽高格式仍与 pp720 一致。 */
   g_step = "fs_mode720";
   pp720 = pp;
   pp720.BackBufferWidth = FS_720_W;
   pp720.BackBufferHeight = FS_720_H;
   memset(&dmex720, 0, sizeof(dmex720));
   dmex720.Size = sizeof(dmex720);
   dmex720.Format = fmt;
   dmex720.ScanLineOrdering = D3DSCANLINEORDERING_PROGRESSIVE;
   if (listed720) {
      dmex720.Width = dm720.Width;
      dmex720.Height = dm720.Height;
      dmex720.RefreshRate = dm720.RefreshRate;
   } else {
      dmex720.Width = FS_720_W;
      dmex720.Height = FS_720_H;
      dmex720.RefreshRate = 0;
   }
   pp720.FullScreen_RefreshRateInHz = dmex720.RefreshRate;
   hr = dev->lpVtbl->ResetEx(dev, &pp720, &dmex720);
   printf("  fs: ResetEx(%ux%u@%u) hr=0x%08lx (display switch 2: to 1280x720)\n", FS_720_W, FS_720_H,
          dmex720.RefreshRate, (unsigned long)hr);
   test_hr(SUCCEEDED(hr), "fs_mode720", hr);
   if (SUCCEEDED(hr)) {
      HRESULT hp = fs_frame_gray(dev, "frame2");
      int ok = fs_read_gray(dev, "frame2", &w2, &h2, &last);
      test_result(SUCCEEDED(hp) && ok && w2 == FS_720_W && h2 == FS_720_H, "fs_read2");
   } else {
      test_skip("fs_read2");
   }
   pump_for_ms(FS_SWITCH_MS);

   /* 第 3 次切换：换回原模式 */
   g_step = "fs_modeback";
   hr = dev->lpVtbl->ResetEx(dev, &pp, &dmex);
   printf("  fs: ResetEx(%ux%u@%u) hr=0x%08lx (display switch 3: back)\n", dm.Width, dm.Height, dmex.RefreshRate,
          (unsigned long)hr);
   test_hr(SUCCEEDED(hr), "fs_modeback", hr);
   if (SUCCEEDED(hr)) {
      HRESULT hp = fs_frame_gray(dev, "frame3");
      int ok = fs_read_gray(dev, "frame3", &w3, &h3, &last);
      test_result(SUCCEEDED(hp) && ok && w3 == dm.Width && h3 == dm.Height, "fs_read3");
   } else {
      test_skip("fs_read3");
   }
   pump_for_ms(FS_SWITCH_MS);

   /* 失去焦点：最小化再还原。全屏独占下最小化会让运行时把设备置成丢失；先记观察到的返回码
      （记录不是判据），还原后等 TestCooperativeLevel 到可 Reset 状态，再 Reset 并重建。 */
   g_step = "fs_focus";
   printf("  fs: focus-loss simulation: minimize, hold %u ms, restore\n", FS_SWITCH_MS);
   ShowWindow(w, SW_MINIMIZE);
   {
      DWORD t0 = GetTickCount();
      HRESULT hc = S_OK;
      for (;;) {
         MSG m;
         while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
         }
         hc = dev->lpVtbl->TestCooperativeLevel(dev);
         if (hc != S_OK || GetTickCount() - t0 >= FS_SWITCH_MS)
            break;
         Sleep(100);
      }
      printf("  fs: minimized TestCooperativeLevel=0x%08lx lost=%s after %lu ms\n", (unsigned long)hc,
             hc != S_OK ? "yes" : "no", (unsigned long)(GetTickCount() - t0));
   }
   pump_for_ms(FS_SWITCH_MS); /* 桌面露出至少 3 秒再回全屏 */
   ShowWindow(w, SW_RESTORE);
   pump_for_ms(FS_SWITCH_MS);
   g_step = "fs_reset";
   {
      DWORD t0 = GetTickCount();
      HRESULT hc = S_OK;
      for (;;) {
         MSG m;
         while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
         }
         hc = dev->lpVtbl->TestCooperativeLevel(dev);
         if (hc == S_OK || hc == D3DERR_DEVICENOTRESET || GetTickCount() - t0 > FS_POLL_MS)
            break;
         Sleep(100);
      }
      printf("  fs: restored TestCooperativeLevel=0x%08lx after %lu ms\n", (unsigned long)hc,
             (unsigned long)(GetTickCount() - t0));
      hr = dev->lpVtbl->ResetEx(dev, &pp, &dmex);
      printf("  fs: ResetEx(after focus loss, %ux%u@%u) hr=0x%08lx (display switch 4: reset)\n", dm.Width, dm.Height,
             dmex.RefreshRate, (unsigned long)hr);
      test_hr(SUCCEEDED(hr), "fs_reset", hr);
   }
   if (SUCCEEDED(hr)) {
      HRESULT hp = fs_frame_gray(dev, "frame4");
      int ok = fs_read_gray(dev, "frame4", &w4, &h4, &last);
      test_result(SUCCEEDED(hp) && ok && w4 == dm.Width && h4 == dm.Height, "fs_rebuild");
   } else {
      test_skip("fs_rebuild");
   }
   pump_for_ms(FS_SWITCH_MS);

   /* Gamma：设一次 0.90、读回核对，再还原原斜坡并核对。SetGammaRamp/GetGammaRamp 没有返回码，
      判据是读回的斜坡取值。 */
   g_step = "fs_gamma";
   {
      int i, d1, d2;
      memset(&ramp_set, 0, sizeof(ramp_set));
      memset(&ramp_got, 0, sizeof(ramp_got));
      /* GetGammaRamp 没有返回码：先把 ramp0 填成恒等斜坡作为最后的处理。设备端没填时 SetGammaRamp
         会把整屏推到全黑 3 秒；读到了再覆盖。 */
      for (i = 0; i < 256; i++)
         ramp0.red[i] = ramp0.green[i] = ramp0.blue[i] = (WORD)(i * 256);
      dev->lpVtbl->GetGammaRamp(dev, 0, &ramp0);
      for (i = 0; i < 256; i++) {
         ramp_set.red[i] = (WORD)((unsigned)ramp0.red[i] * FS_GAMMA_PCT / 100);
         ramp_set.green[i] = (WORD)((unsigned)ramp0.green[i] * FS_GAMMA_PCT / 100);
         ramp_set.blue[i] = (WORD)((unsigned)ramp0.blue[i] * FS_GAMMA_PCT / 100);
      }
      gamma_set = 1;
      dev->lpVtbl->SetGammaRamp(dev, 0, D3DSGR_CALIBRATE, &ramp_set);
      pump_for_ms(FS_SWITCH_MS);
      dev->lpVtbl->GetGammaRamp(dev, 0, &ramp_got);
      d1 = gamma_max_diff(&ramp_got, &ramp_set);
      printf("  fs: gamma set %d%%: readback [128]=%u/%u/%u want=%u/%u/%u max_diff=%d tol=%d\n", FS_GAMMA_PCT,
             ramp_got.red[128], ramp_got.green[128], ramp_got.blue[128], ramp_set.red[128], ramp_set.green[128],
             ramp_set.blue[128], d1, FS_GAMMA_TOL);
      dev->lpVtbl->SetGammaRamp(dev, 0, D3DSGR_CALIBRATE, &ramp0);
      pump_for_ms(FS_SWITCH_MS);
      dev->lpVtbl->GetGammaRamp(dev, 0, &ramp_got);
      d2 = gamma_max_diff(&ramp_got, &ramp0);
      gamma_set = 0;
      printf("  fs: gamma restored: readback [128]=%u/%u/%u want=%u/%u/%u max_diff=%d tol=%d\n", ramp_got.red[128],
             ramp_got.green[128], ramp_got.blue[128], ramp0.red[128], ramp0.green[128], ramp0.blue[128], d2,
             FS_GAMMA_TOL);
      test_result(d1 <= FS_GAMMA_TOL && d2 <= FS_GAMMA_TOL, "fs_gamma");
   }
   pump_for_ms(FS_SWITCH_MS);

   /* 第 5 次切换：退出全屏（释放设备，运行时恢复原模式），再核对模式真的回来了 */
   g_step = "fs_exit";
   if (gamma_set)
      dev->lpVtbl->SetGammaRamp(dev, 0, D3DSGR_CALIBRATE, &ramp0); /* 异常路径也还原斜坡 */
   dev->lpVtbl->Release(dev);
   dev = NULL;
   ShowWindow(w, SW_HIDE);
   DestroyWindow(w);
   w = NULL;
   memset(&after, 0, sizeof(after));
   hr = d9->lpVtbl->GetAdapterDisplayMode(d9, g_adapter, &after);
   {
      int same = SUCCEEDED(hr) && after.Width == dm.Width && after.Height == dm.Height && after.Format == dm.Format;
      printf("  fs: after release display mode %ux%u fmt=0x%08lx (entered with %ux%u fmt=0x%08lx) hr=0x%08lx "
             "restored=%s\n",
             after.Width, after.Height, (unsigned long)after.Format, dm.Width, dm.Height,
             (unsigned long)dm.Format, (unsigned long)hr, same ? "yes" : "no");
      test_result(same, "fs_exit");
   }
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -fsreset：窗口建设备后 Reset 到全屏，复现 TrackMania 的切全屏路径 ------------------------------------
 * 用法：d3d9probe -fsreset（只在开发板上运行）。
 *
 * 这条路径与 -fs 不同：-fs 直接按全屏参数建 D3D9Ex 设备（CreateDeviceEx 交 D3DDISPLAYMODEEX），
 * 本模式先按窗口 640×480 建普通 D3D9 设备（Direct3DCreate9 + CreateDevice），再 Reset 到全屏
 * 1920×1080。开发板上 TrackMania 走的是后一条（x86 程序，先窗口建设备再切全屏），
 * 见 docs/d3d9/present/fullscreen/README.md 的"窗口建设备后 Reset 到全屏"。
 *
 * 画面与安全（防闪烁规则见 docs/testing/display-safety.md）：窗口类背景刷与清屏色都是中灰
 * （128,128,128），全程只有这一种颜色，不换色、不逐帧变化。窗口从 640×480 变成全屏尺寸时
 * 是同色放大，没有亮暗或颜色跳变。
 *
 * 判据：fr_window（窗口）、fr_create（窗口建设备）、fr_reset（Reset 到全屏）、
 * fr_present（清屏一帧并 Present）、fr_rect（Reset 后客户区是 1920×1080；全屏窗口
 * 去掉边框后窗口矩形与客户区相同，探针同时打印两者）、fr_coop（10 秒内每次
 * TestCooperativeLevel 都是 D3D_OK）。其余行只记录。
 *
 * -fsgame（用法 d3d9probe -fsgame，只在开发板上运行）走同一路径，差别只在 TrackMania 的读数上：
 *   - 建设备参数：后备缓冲 A8R8G8B8（开发板上游戏的两份全屏主表面是格式 21），自动深度模板
 *     D24S8（游戏建设备与 Reset 时运行时各建一份 D24S8 深度面），清屏带目标、深度与模板三项；
 *   - Reset 之后不是只交一帧再等，而是按游戏主循环连续呈现 10 秒：每帧先 TestCooperativeLevel，
 *     为 D3D_OK 才清屏并 Present，Present 之后发一次事件查询并带 D3DGETDATA_FLUSH 轮询到完成
 *     （游戏第一帧之后到达驱动的正是这一组调用）。游戏在第一次 Present 之后就销毁设备，第二帧
 *     的 API 返回码从未有过读数，本模式补上它；
 *   - 另记录游戏可能据以判断硬件的几项应答：GetAvailableTextureMem、GetAdapterIdentifier 的
 *     驱动版本与厂商号、全屏 A8R8G8B8 后备缓冲的 CheckDeviceType 与 D24S8 的 CheckDepthStencilMatch。
 *   多一项判据 fr_loop：10 秒内每次 Present 都是 D3D_OK，且成功的帧数不少于 FR_GAME_MIN_PRESENTS。
 *   画面与 -fsreset 相同：每帧都是同一中灰，帧与帧之间没有变化。
 */
#define FR_WIN_W 640u
#define FR_WIN_H 480u
#define FR_FS_W 1920u
#define FR_FS_H 1080u
#define FR_COOP_MS 10000u /* TestCooperativeLevel 的观察窗口 */
#define FR_POLL_MS 100u   /* 观察窗口里的轮询间隔 */
#define FR_BG 0xFF808080ul /* 中灰（D3DCOLOR_XRGB(128,128,128)）：全程唯一的画面颜色 */
#define FR_GAME_FRAME_MS 33u /* -fsgame 循环的帧间隔：约每秒 30 帧，不压满 GPU */
/* -fsgame 在 10 秒里至少要成功呈现的帧数。x86 程序经模拟层运行，按每秒 3 帧的下限取，
   只用来区分"循环在走"与"第一帧之后就停了" */
#define FR_GAME_MIN_PRESENTS 30u
#define FR_GAME_QUERY_MS 1000u /* -fsgame 每帧事件查询等完成的上限 */

/* -fsblack 的取值。画面只有深灰 FB_BG 一种颜色（见文件头"-fsblack 的画面"）。
   一帧的取样点全部落在 FB_WANT ± FB_TOL 内算"深灰"，全部每个通道都不大于 FB_BLACK_MAX 算"黑"，其余算"别的"。
   前 FB_WARM_MS 毫秒是进全屏后的过渡（DWM 接手、模式提交），这段的帧只记数不判。 */
#define FB_BG 0xFF202020ul    /* 深灰（D3DCOLOR_XRGB(32,32,32)）：全程唯一的画面颜色 */
#define FB_WANT 0x00202020ul  /* 读回期望值（忽略 Alpha），按 0x00RRGGBB 拼 */
#define FB_TOL 6              /* 深灰的容差：滤波与格式往返差不了这么多 */
#define FB_BLACK_MAX 4        /* 每个通道都不大于它算黑（Linkr 截到的黑帧是纯黑） */
#define FB_WARM_MS 1000u      /* 判定窗口从循环开始 1 秒后算起 */
#define FB_MIN_FRAMES 20u     /* 判定窗口里至少要有的成功帧数：每帧有三次读回，x86 经模拟层运行，按每秒 2 帧取下限 */
#define FB_SRC 64u            /* 呈现源读回：后备缓冲正中 64x64 */
#define FB_LOG_CHANGES 16u    /* 分类变化逐行打印的上限，之后只计数 */

/* 窗口矩形：Reset 前后各打一次，之后变了再打。宽高按客户区算（判据看客户区）。 */
static void
fr_print_rect(HWND w, const char *tag)
{
   RECT wr, cr;
   memset(&wr, 0, sizeof(wr));
   memset(&cr, 0, sizeof(cr));
   if (!GetWindowRect(w, &wr) || !GetClientRect(w, &cr)) {
      printf("  fsreset: %s window rect unavailable gle=%lu\n", tag, (unsigned long)GetLastError());
      return;
   }
   printf("  fsreset: %s window=(%ld,%ld)-(%ld,%ld) %ldx%ld client=%ldx%ld\n", tag, (long)wr.left, (long)wr.top,
          (long)wr.right, (long)wr.bottom, (long)(wr.right - wr.left), (long)(wr.bottom - wr.top),
          (long)(cr.right - cr.left), (long)(cr.bottom - cr.top));
}

/* GetDeviceCaps：与全屏呈现有关的几项（Caps2 的 FLIPINTERVAL/FLIPNOVSYNC、PresentationIntervals、
   DevCaps 的 DRAWPRIMITIVES2EX 等）。只记录，不判。 */
static void
fr_print_caps(IDirect3DDevice9 *dev, const char *tag)
{
   D3DCAPS9 caps;
   HRESULT hr;
   memset(&caps, 0, sizeof(caps));
   hr = dev->lpVtbl->GetDeviceCaps(dev, &caps);
   if (FAILED(hr)) {
      printf("  fsreset: %s GetDeviceCaps hr=0x%08lx\n", tag, (unsigned long)hr);
      return;
   }
   printf("  fsreset: %s GetDeviceCaps hr=0x%08lx DeviceType=%lu Caps=0x%08lx Caps2=0x%08lx "
          "PresentationIntervals=0x%08lx DevCaps=0x%08lx\n",
          tag, (unsigned long)hr, (unsigned long)caps.DeviceType, (unsigned long)caps.Caps,
          (unsigned long)caps.Caps2, (unsigned long)caps.PresentationIntervals, (unsigned long)caps.DevCaps);
}

/* -fsgame：游戏可能据以判断硬件的几项应答，只记录、不判。display_fmt 是全屏显示模式的格式
   （桌面格式，16 位桌面时是换成的 X8R8G8B8）。DriverVersion 按 D3DADAPTER_IDENTIFIER9 的约定拆成
   四段：HighPart 是产品号与版本号，LowPart 是子版本号与构建号。 */
static void
fr_print_game_info(IDirect3D9 *d9, IDirect3DDevice9 *dev, D3DFORMAT display_fmt)
{
   D3DADAPTER_IDENTIFIER9 id;
   HRESULT hr;
   const UINT mem = dev->lpVtbl->GetAvailableTextureMem(dev);
   printf("  fsgame: GetAvailableTextureMem=%u bytes (%u MiB)\n", mem, mem >> 20);
   memset(&id, 0, sizeof(id));
   hr = d9->lpVtbl->GetAdapterIdentifier(d9, g_adapter, 0, &id);
   printf("  fsgame: GetAdapterIdentifier hr=0x%08lx driver=\"%.64s\" desc=\"%.64s\" version=%u.%u.%u.%u "
          "vendor=0x%08lx device=0x%08lx subsys=0x%08lx revision=%lu whql=%lu\n",
          (unsigned long)hr, id.Driver, id.Description, (unsigned)HIWORD(id.DriverVersion.HighPart),
          (unsigned)LOWORD(id.DriverVersion.HighPart), (unsigned)HIWORD(id.DriverVersion.LowPart),
          (unsigned)LOWORD(id.DriverVersion.LowPart), (unsigned long)id.VendorId, (unsigned long)id.DeviceId,
          (unsigned long)id.SubSysId, (unsigned long)id.Revision, (unsigned long)id.WHQLLevel);
   hr = d9->lpVtbl->CheckDeviceType(d9, g_adapter, D3DDEVTYPE_HAL, display_fmt, D3DFMT_A8R8G8B8, FALSE);
   printf("  fsgame: CheckDeviceType(HAL, display=0x%08lx, backbuffer=A8R8G8B8, fullscreen) hr=0x%08lx\n",
          (unsigned long)display_fmt, (unsigned long)hr);
   hr = d9->lpVtbl->CheckDepthStencilMatch(d9, g_adapter, D3DDEVTYPE_HAL, display_fmt, D3DFMT_A8R8G8B8,
                                           D3DFMT_D24S8);
   printf("  fsgame: CheckDepthStencilMatch(display=0x%08lx, A8R8G8B8, D24S8) hr=0x%08lx\n",
          (unsigned long)display_fmt, (unsigned long)hr);
}

/* -fsgame 的第 4 步：按游戏主循环的形状连续呈现 FR_COOP_MS。每帧先 TestCooperativeLevel，为
   D3D_OK 才 BeginScene、Clear（目标、深度、模板，中灰）、EndScene、Present；Present 之后对事件查询
   Issue(END) 并带 D3DGETDATA_FLUSH 轮询到完成，至多 FR_GAME_QUERY_MS。每个返回码第一次出现与每次
   变化各写一行，带帧号与毫秒数。*coop_ok 写这段时间里 TestCooperativeLevel 是否一直是 D3D_OK；
   返回值是 Present 是否每次都是 D3D_OK 且成功帧数不少于 FR_GAME_MIN_PRESENTS（fr_loop）。 */
static int
fr_game_loop(IDirect3DDevice9 *dev, HWND w, int *coop_ok)
{
   IDirect3DQuery9 *q = NULL;
   HRESULT hq;
   HRESULT last_coop = (HRESULT)0x7FFFFFFF, last_present = (HRESULT)0x7FFFFFFF, last_get = (HRESULT)0x7FFFFFFF;
   unsigned frames = 0, present_ok = 0, present_fail = 0, coop_bad = 0, query_timeouts = 0;
   RECT last_cr;
   int have_cr = 0;
   const DWORD t0 = GetTickCount();

   *coop_ok = 1;
   memset(&last_cr, 0, sizeof(last_cr));
   hq = dev->lpVtbl->CreateQuery(dev, D3DQUERYTYPE_EVENT, &q);
   printf("  fsgame: CreateQuery(EVENT) hr=0x%08lx query=%p\n", (unsigned long)hq, (void *)q);
   if (FAILED(hq))
      q = NULL;
   for (;;) {
      MSG m;
      RECT cr;
      HRESULT hc;
      DWORD now;
      while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
         TranslateMessage(&m);
         DispatchMessageA(&m);
      }
      hc = dev->lpVtbl->TestCooperativeLevel(dev);
      if (hc != last_coop) {
         printf("  fsgame: TestCooperativeLevel=0x%08lx at %lu ms (frame %u)\n", (unsigned long)hc,
                (unsigned long)(GetTickCount() - t0), frames);
         last_coop = hc;
      }
      if (hc != D3D_OK) {
         *coop_ok = 0;
         ++coop_bad;
      } else {
         const HRESULT hb = dev->lpVtbl->BeginScene(dev);
         const HRESULT hcl = dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL,
                                                (D3DCOLOR)FR_BG, 1.0f, 0);
         const HRESULT he = dev->lpVtbl->EndScene(dev);
         const HRESULT hp = dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL);
         ++frames;
         if (hp == D3D_OK)
            ++present_ok;
         else
            ++present_fail;
         if (hp != last_present || FAILED(hb) || FAILED(hcl) || FAILED(he)) {
            printf("  fsgame: frame %u at %lu ms BeginScene/Clear/EndScene/Present hr=0x%08lx/0x%08lx/0x%08lx/0x%08lx\n",
                   frames, (unsigned long)(GetTickCount() - t0), (unsigned long)hb, (unsigned long)hcl,
                   (unsigned long)he, (unsigned long)hp);
            last_present = hp;
         }
         if (q) {
            const DWORD qs = GetTickCount();
            HRESULT hg = q->lpVtbl->Issue(q, D3DISSUE_END);
            if (SUCCEEDED(hg)) {
               do {
                  hg = q->lpVtbl->GetData(q, NULL, 0, D3DGETDATA_FLUSH);
               } while (hg == S_FALSE && GetTickCount() - qs < FR_GAME_QUERY_MS);
               if (hg == S_FALSE)
                  ++query_timeouts;
            }
            if (hg != last_get) {
               printf("  fsgame: frame %u event query Issue/GetData(FLUSH) hr=0x%08lx after %lu ms\n", frames,
                      (unsigned long)hg, (unsigned long)(GetTickCount() - qs));
               last_get = hg;
            }
         }
      }
      if (GetClientRect(w, &cr) && (!have_cr || cr.right != last_cr.right || cr.bottom != last_cr.bottom)) {
         printf("  fsgame: client rect %ldx%ld at %lu ms\n", (long)(cr.right - cr.left), (long)(cr.bottom - cr.top),
                (unsigned long)(GetTickCount() - t0));
         last_cr = cr;
         have_cr = 1;
      }
      now = GetTickCount();
      if (now - t0 >= FR_COOP_MS)
         break;
      Sleep(FR_GAME_FRAME_MS);
   }
   if (q)
      q->lpVtbl->Release(q);
   printf("  fsgame: loop %u ms frames=%u present_ok=%u present_fail=%u coop_not_ok=%u query_timeouts=%u "
          "min_presents=%u final_coop=0x%08lx final_present=0x%08lx\n",
          FR_COOP_MS, frames, present_ok, present_fail, coop_bad, query_timeouts, FR_GAME_MIN_PRESENTS,
          (unsigned long)last_coop, (unsigned long)last_present);
   return present_fail == 0 && present_ok >= FR_GAME_MIN_PRESENTS;
}

/* ---- -fsblack：逐帧判黑帧 -------------------------------------------------------------------------------
 * 开发板上 TrackMania 全屏时屏上菜单与全黑交替。本模式按游戏建设备与每帧调用的最短几步复现：建设备参数同
 * -fsgame（窗口 640x480 建普通 D3D9 设备，Reset 到全屏 1920x1080、A8R8G8B8、BackBufferCount=1、DISCARD、
 * 自动 D24S8），另按游戏取 MIXED 顶点处理、D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL 与 IMMEDIATE 呈现间隔。每帧：
 *   1. 渲染目标设成 1920x1080 A8R8G8B8 渲染目标纹理，清成深灰（游戏先把场景画进同尺寸的渲染目标纹理）；
 *   2. 渲染目标换回后备缓冲，用固定功能画一个铺满全屏、采样那张纹理的四边形（游戏最后一步也是全屏四边形）；
 *   3. EndScene 之后把后备缓冲正中 64x64 StretchRect 到小渲染目标再 GetRenderTargetData 读回（呈现源）；
 *   4. Present；
 *   5. GetFrontBufferData 读前缓冲，取 3x3 九个点（前缓冲）；
 *   6. 从整屏 DC 取同样九个点（屏上：DWM 合成之后的像素）。
 * 另在判定窗口的起点与终点各读一次内核的 Escape 0xE03 DISP_STATE（公开级、只读），打印光圈基址、已映射
 * 字节、MAP 与 UNMAP 次数、翻页与拒绝次数，供人工对照 DWM 有没有重绑扫描用的分配。
 * 内核驱动不再报扫描段填充计数，fb_scanout 没有可判的读数，记 SKIP 并写明原因。
 * 判据：fb_objects（资源建成）、fb_loop（判定窗口里每次 Present 都是 D3D_OK，成功帧不少于 FB_MIN_FRAMES）、
 * fb_source（呈现源每帧都是深灰）、fb_front（前缓冲每帧都是深灰）、fb_screen（屏上每帧都是深灰）、
 * fb_scanout（扫描段填充计数已退役，SKIP）。 */
enum { FB_GRAY = 0, FB_BLACK = 1, FB_OTHER = 2, FB_FAIL = 3 };

typedef struct fb_counts {
   unsigned n[4];      /* 判定窗口里各分类的帧数，下标是 FB_GRAY 等 */
   int last;           /* 上一帧的分类（含过渡期），打印变化用；-1 = 还没有 */
   unsigned changes;   /* 分类变化次数 */
} fb_counts;

static const char *
fb_class_name(int c)
{
   static const char *const names[] = {"gray", "black", "other", "read-failed"};
   return (c >= 0 && c <= FB_FAIL) ? names[c] : "?";
}

/* 一个像素（0x00RRGGBB）的分类 */
static int
fb_class_px(unsigned long px)
{
   const int r = (int)((px >> 16) & 0xFF), g = (int)((px >> 8) & 0xFF), b = (int)(px & 0xFF);
   const int wr = (int)((FB_WANT >> 16) & 0xFF), wg = (int)((FB_WANT >> 8) & 0xFF), wb = (int)(FB_WANT & 0xFF);
   if (abs(r - wr) <= FB_TOL && abs(g - wg) <= FB_TOL && abs(b - wb) <= FB_TOL)
      return FB_GRAY;
   if (r <= FB_BLACK_MAX && g <= FB_BLACK_MAX && b <= FB_BLACK_MAX)
      return FB_BLACK;
   return FB_OTHER;
}

/* 一帧的分类：全部深灰才算深灰，全部黑才算黑，混着的算别的。acc 从 -1 起。 */
static int
fb_merge(int acc, int cls)
{
   if (acc < 0)
      return cls;
   return acc == cls ? acc : FB_OTHER;
}

/* 记一帧：判定窗口里的帧计数；分类变了写一行（前 FB_LOG_CHANGES 次），带帧号、时刻与头三个取样 */
static void
fb_note(fb_counts *c, const char *what, int cls, unsigned frame, DWORD ms, int in_window, const unsigned long *px,
        HRESULT hr)
{
   if (in_window)
      ++c->n[cls];
   if (cls != c->last) {
      ++c->changes;
      if (c->changes <= FB_LOG_CHANGES)
         printf("  fsblack: %-6s frame %u at %lu ms -> %s (samples 0x%06lx 0x%06lx 0x%06lx, hr=0x%08lx)%s\n", what,
                frame, (unsigned long)ms, fb_class_name(cls), px[0], px[1], px[2], (unsigned long)hr,
                in_window ? "" : " (warm-up, not judged)");
      c->last = cls;
   }
}

/* 锁住系统内存表面读点：n 个点的 0x00RRGGBB。回 S_OK 或锁定的返回码。 */
static HRESULT
fb_read_points(IDirect3DSurface9 *s, const POINT *pts, unsigned n, unsigned long *px)
{
   D3DLOCKED_RECT lr;
   HRESULT hr = s->lpVtbl->LockRect(s, &lr, NULL, D3DLOCK_READONLY);
   if (FAILED(hr))
      return hr;
   for (unsigned i = 0; i < n; i++) {
      const DWORD *row = (const DWORD *)((const BYTE *)lr.pBits + (size_t)pts[i].y * (size_t)lr.Pitch);
      px[i] = (unsigned long)(row[pts[i].x] & 0x00FFFFFFu);
   }
   s->lpVtbl->UnlockRect(s);
   return S_OK;
}

/* 读内核的 Escape 0xE03 DISP_STATE（公开级，只要适配器句柄）。适配器按显示器的 GDI 设备名打开：
   D3D9 适配器所在的显示器由本项目的 GPU 内核驱动驱动时读得到；虚拟显示器或别家驱动回失败。回 1 = 读到。 */
static int
fb_disp_state(HMONITOR mon, rkgpu_disp_state *out)
{
   HMODULE gdi = GetModuleHandleA("gdi32.dll");
   sh_kmt_fn open_hdc = sh_kmt_proc(gdi, "D3DKMTOpenAdapterFromHdc");
   sh_kmt_fn escape = sh_kmt_proc(gdi, "D3DKMTEscape");
   sh_kmt_fn close_adapter = sh_kmt_proc(gdi, "D3DKMTCloseAdapter");
   static uint8_t buf[RKGPU_ESC_ARGS_OFFSET + sizeof(rkgpu_disp_state)];
   rkgpu_esc_hdr *h = (rkgpu_esc_hdr *)buf;
   MONITORINFOEXA mi;
   D3DKMT_OPENADAPTERFROMHDC oa;
   D3DKMT_ESCAPE e;
   D3DKMT_CLOSEADAPTER ca;
   NTSTATUS nt;
   HDC dc;
   int ok = 0;

   if (!open_hdc || !escape || !close_adapter || !mon)
      return 0;
   memset(&mi, 0, sizeof(mi));
   mi.cbSize = sizeof(mi);
   if (!GetMonitorInfoA(mon, (MONITORINFO *)&mi))
      return 0;
   dc = CreateDCA("DISPLAY", mi.szDevice, NULL, NULL);
   if (!dc)
      return 0;
   memset(&oa, 0, sizeof(oa));
   oa.hDc = dc;
   nt = open_hdc(&oa);
   DeleteDC(dc);
   if (nt != 0)
      return 0;
   memset(buf, 0, sizeof(buf));
   h->magic = RKGPU_ESC_MAGIC;
   h->abi = RKGPU_WDDM_ABI_VERSION;
   h->total_size = (uint32_t)sizeof(buf);
   h->args_size = 0;
   h->status = 0;
   h->code = RKGPU_ESC_DISP_STATE;
   h->user_tag = 0x44394642ull; /* 'D9FB'：工具私用，内核原样回写 */
   memset(&e, 0, sizeof(e));
   e.hAdapter = oa.hAdapter;
   e.Type = D3DKMT_ESCAPE_DRIVERPRIVATE;
   e.pPrivateDriverData = buf;
   e.PrivateDriverDataSize = (UINT)sizeof(buf);
   nt = escape(&e);
   if (nt == 0 && h->status == 0 && h->args_size >= (uint32_t)sizeof(*out)) {
      memcpy(out, buf + RKGPU_ESC_ARGS_OFFSET, sizeof(*out));
      ok = out->Size >= (uint32_t)sizeof(*out);
   }
   memset(&ca, 0, sizeof(ca));
   ca.hAdapter = oa.hAdapter;
   close_adapter(&ca);
   return ok;
}

static void
fb_print_disp(const char *tag, const rkgpu_disp_state *s)
{
   printf("  fsblack: disp_state %s mapped_bytes=%llu map=%llu unmap=%llu flip=%llu flip_reject=%llu "
          "scan_pa=0x%llx/0x%llx\n",
          tag, (unsigned long long)s->MappedBytes, (unsigned long long)s->MapCount,
          (unsigned long long)s->UnmapCount, (unsigned long long)s->FlipCount, (unsigned long long)s->FlipReject,
          (unsigned long long)s->ScanPa[0], (unsigned long long)s->ScanPa[1]);
}

/* 前置没过时 -fsblack 的各项 */
static void
fb_skip_all(void)
{
   test_skip("fb_objects");
   test_skip("fb_loop");
   test_skip("fb_source");
   test_skip("fb_front");
   test_skip("fb_screen");
   test_skip("fb_scanout");
}

/* -fsgame 与 -fsblack 的循环判据在前置失败时的 SKIP */
static void
fr_skip_loop(void)
{
   if (g_fsblack)
      fb_skip_all();
   else if (g_fsgame)
      test_skip("fr_loop");
}

/* 一个分类的判定：判定窗口里每帧都是深灰，且至少有一帧 */
static void
fb_judge(const fb_counts *c, const char *what, const char *name)
{
   const int ok = c->n[FB_GRAY] > 0 && c->n[FB_BLACK] == 0 && c->n[FB_OTHER] == 0 && c->n[FB_FAIL] == 0;
   printf("  fsblack: %-6s gray=%u black=%u other=%u read_failed=%u changes=%u\n", what, c->n[FB_GRAY],
          c->n[FB_BLACK], c->n[FB_OTHER], c->n[FB_FAIL], c->changes);
   test_result(ok, name);
}

/* -fsblack 的循环（Reset 到全屏、清过一帧之后调）。*coop_ok 写这段时间里 TestCooperativeLevel 是否一直是
   D3D_OK（fr_coop 用）。各项判据在这里写。 */
static void
fb_loop(IDirect3D9 *d9, IDirect3DDevice9 *dev, HWND w, int *coop_ok)
{
   typedef struct fb_vtx {
      float x, y, z, rhw, u, v;
   } fb_vtx;
   const float fw = (float)FR_FS_W, fh = (float)FR_FS_H;
   /* 铺满全屏的四边形：像素中心对齐（-0.5），纹理坐标 0..1，最近点采样 */
   const fb_vtx quad[4] = {
      {-0.5f, -0.5f, 0.0f, 1.0f, 0.0f, 0.0f},
      {fw - 0.5f, -0.5f, 0.0f, 1.0f, 1.0f, 0.0f},
      {-0.5f, fh - 0.5f, 0.0f, 1.0f, 0.0f, 1.0f},
      {fw - 0.5f, fh - 0.5f, 0.0f, 1.0f, 1.0f, 1.0f},
   };
   IDirect3DTexture9 *rtt = NULL;
   IDirect3DSurface9 *rtt_s = NULL, *bb = NULL, *small_rt = NULL, *small_sys = NULL, *front = NULL;
   HRESULT hr[6];
   fb_counts src, fr, scr;
   rkgpu_disp_state ds0, ds1;
   int have_ds0 = 0, have_ds1 = 0, ds0_tried = 0, draw_logged = 0;
   unsigned frames = 0, measured = 0, present_ok = 0, present_fail = 0, coop_bad = 0;
   HRESULT last_present = (HRESULT)0x7FFFFFFF;
   POINT pts[9];
   HMONITOR mon = d9->lpVtbl->GetAdapterMonitor(d9, g_adapter);
   DWORD t0;

   memset(&src, 0, sizeof(src));
   memset(&fr, 0, sizeof(fr));
   memset(&scr, 0, sizeof(scr));
   src.last = fr.last = scr.last = -1;
   for (unsigned i = 0; i < 9; i++) {
      pts[i].x = (LONG)(FR_FS_W * (i % 3 + 1) / 4);
      pts[i].y = (LONG)(FR_FS_H * (i / 3 + 1) / 4);
   }

   g_step = "fb_objects";
   hr[0] = dev->lpVtbl->CreateTexture(dev, FR_FS_W, FR_FS_H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                      D3DPOOL_DEFAULT, &rtt, NULL);
   hr[1] = rtt ? rtt->lpVtbl->GetSurfaceLevel(rtt, 0, &rtt_s) : E_FAIL;
   hr[2] = dev->lpVtbl->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
   hr[3] = dev->lpVtbl->CreateRenderTarget(dev, FB_SRC, FB_SRC, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE,
                                           &small_rt, NULL);
   hr[4] = dev->lpVtbl->CreateOffscreenPlainSurface(dev, FB_SRC, FB_SRC, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM,
                                                    &small_sys, NULL);
   hr[5] = dev->lpVtbl->CreateOffscreenPlainSurface(dev, FR_FS_W, FR_FS_H, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM,
                                                    &front, NULL);
   printf("  fsblack: objects rt_texture/level/back_buffer/src_rt/src_sysmem/front_sysmem "
          "hr=0x%08lx/0x%08lx/0x%08lx/0x%08lx/0x%08lx/0x%08lx\n",
          (unsigned long)hr[0], (unsigned long)hr[1], (unsigned long)hr[2], (unsigned long)hr[3],
          (unsigned long)hr[4], (unsigned long)hr[5]);
   {
      int ok = 1;
      for (unsigned i = 0; i < 6; i++)
         ok = ok && SUCCEEDED(hr[i]);
      ok = ok && rtt_s && bb && small_rt && small_sys && front;
      test_result(ok, "fb_objects");
      if (!ok) {
         test_skip("fb_loop");
         test_skip("fb_source");
         test_skip("fb_front");
         test_skip("fb_screen");
         test_skip("fb_scanout");
         *coop_ok = 0;
         goto out;
      }
   }

   /* 固定功能采样一张纹理：状态在循环里不变，设一次 */
   dev->lpVtbl->SetVertexShader(dev, NULL);
   dev->lpVtbl->SetPixelShader(dev, NULL);
   dev->lpVtbl->SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_TEX1);
   dev->lpVtbl->SetRenderState(dev, D3DRS_ZENABLE, D3DZB_FALSE);
   dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, FALSE);
   dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
   dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHABLENDENABLE, FALSE);
   dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
   dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
   dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
   dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
   dev->lpVtbl->SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
   dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
   dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
   dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_ADDRESSU, D3DTADDRESS_CLAMP);
   dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_ADDRESSV, D3DTADDRESS_CLAMP);

   g_step = "fb_loop";
   t0 = GetTickCount();
   for (;;) {
      MSG m;
      const DWORD ms = GetTickCount() - t0;
      const int in_window = ms >= FB_WARM_MS;
      HRESULT hc;
      while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
         TranslateMessage(&m);
         DispatchMessageA(&m);
      }
      if (in_window && !ds0_tried) {
         ds0_tried = 1;
         have_ds0 = fb_disp_state(mon, &ds0);
         if (have_ds0)
            fb_print_disp("window-start", &ds0);
         else
            printf("  fsblack: disp_state window-start not readable (Escape 0xE03 on the adapter of this "
                   "monitor failed; fb_scanout is SKIP)\n");
      }
      hc = dev->lpVtbl->TestCooperativeLevel(dev);
      if (hc != D3D_OK) {
         if (coop_bad == 0)
            printf("  fsblack: TestCooperativeLevel=0x%08lx at %lu ms (frame %u)\n", (unsigned long)hc,
                   (unsigned long)ms, frames);
         *coop_ok = 0;
         ++coop_bad;
      } else {
         unsigned long px[9];
         HRESULT hd[6], hs, hp, hf;
         int cls;
         const RECT sr = {(LONG)(FR_FS_W / 2 - FB_SRC / 2), (LONG)(FR_FS_H / 2 - FB_SRC / 2),
                          (LONG)(FR_FS_W / 2 + FB_SRC / 2), (LONG)(FR_FS_H / 2 + FB_SRC / 2)};

         /* 1、2：渲染目标纹理清深灰，再整屏画到后备缓冲 */
         hd[0] = dev->lpVtbl->BeginScene(dev);
         hd[1] = dev->lpVtbl->SetRenderTarget(dev, 0, rtt_s);
         hd[2] = dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, (D3DCOLOR)FB_BG, 1.0f, 0);
         hd[3] = dev->lpVtbl->SetRenderTarget(dev, 0, bb);
         dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)rtt);
         hd[4] = dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, quad, sizeof(quad[0]));
         dev->lpVtbl->SetTexture(dev, 0, NULL);
         hd[5] = dev->lpVtbl->EndScene(dev);
         if (!draw_logged && (FAILED(hd[0]) || FAILED(hd[1]) || FAILED(hd[2]) || FAILED(hd[3]) || FAILED(hd[4]) ||
                              FAILED(hd[5]))) {
            draw_logged = 1;
            printf("  fsblack: frame %u BeginScene/SetRT(texture)/Clear/SetRT(back buffer)/DrawPrimitiveUP/EndScene "
                   "hr=0x%08lx/0x%08lx/0x%08lx/0x%08lx/0x%08lx/0x%08lx (first failure only)\n",
                   frames, (unsigned long)hd[0], (unsigned long)hd[1], (unsigned long)hd[2], (unsigned long)hd[3],
                   (unsigned long)hd[4], (unsigned long)hd[5]);
         }

         /* 3：呈现源——后备缓冲正中 64x64 读回，全部像素参与分类 */
         hs = dev->lpVtbl->StretchRect(dev, bb, &sr, small_rt, NULL, D3DTEXF_POINT);
         if (SUCCEEDED(hs))
            hs = dev->lpVtbl->GetRenderTargetData(dev, small_rt, small_sys);
         cls = FB_FAIL;
         memset(px, 0, sizeof(px));
         if (SUCCEEDED(hs)) {
            D3DLOCKED_RECT lr;
            hs = small_sys->lpVtbl->LockRect(small_sys, &lr, NULL, D3DLOCK_READONLY);
            if (SUCCEEDED(hs)) {
               cls = -1;
               for (unsigned y = 0; y < FB_SRC; y++) {
                  const DWORD *row = (const DWORD *)((const BYTE *)lr.pBits + (size_t)y * (size_t)lr.Pitch);
                  for (unsigned x = 0; x < FB_SRC; x++)
                     cls = fb_merge(cls, fb_class_px((unsigned long)(row[x] & 0x00FFFFFFu)));
               }
               px[0] = (unsigned long)(((const DWORD *)lr.pBits)[0] & 0x00FFFFFFu);
               px[1] = (unsigned long)(((const DWORD *)((const BYTE *)lr.pBits + (size_t)(FB_SRC / 2) *
                                                                                (size_t)lr.Pitch))[FB_SRC / 2] &
                                       0x00FFFFFFu);
               px[2] = (unsigned long)(((const DWORD *)((const BYTE *)lr.pBits + (size_t)(FB_SRC - 1) *
                                                                                (size_t)lr.Pitch))[FB_SRC - 1] &
                                       0x00FFFFFFu);
               small_sys->lpVtbl->UnlockRect(small_sys);
            }
         }
         fb_note(&src, "source", cls, frames + 1, ms, in_window, px, hs);

         /* 4：呈现 */
         hp = dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL);
         if (hp == D3D_OK) {
            if (in_window)
               ++present_ok;
         } else {
            ++present_fail;
         }
         if (hp != last_present) {
            printf("  fsblack: frame %u at %lu ms Present hr=0x%08lx\n", frames + 1, (unsigned long)ms,
                   (unsigned long)hp);
            last_present = hp;
         }

         /* 5：前缓冲 */
         memset(px, 0, sizeof(px));
         hf = dev->lpVtbl->GetFrontBufferData(dev, 0, front);
         if (SUCCEEDED(hf))
            hf = fb_read_points(front, pts, 9, px);
         cls = FB_FAIL;
         if (SUCCEEDED(hf)) {
            cls = -1;
            for (unsigned i = 0; i < 9; i++)
               cls = fb_merge(cls, fb_class_px(px[i]));
         }
         fb_note(&fr, "front", cls, frames + 1, ms, in_window, px, hf);

         /* 6：屏上（整屏 DC，DWM 合成之后）。GetPixel 回 0x00BBGGRR，换成 0x00RRGGBB */
         memset(px, 0, sizeof(px));
         {
            HDC sdc = GetDC(NULL);
            cls = FB_FAIL;
            if (sdc) {
               cls = -1;
               for (unsigned i = 0; i < 9; i++) {
                  POINT p = pts[i];
                  COLORREF c;
                  ClientToScreen(w, &p);
                  c = GetPixel(sdc, p.x, p.y);
                  if (c == CLR_INVALID) {
                     cls = FB_FAIL;
                     break;
                  }
                  px[i] = ((unsigned long)GetRValue(c) << 16) | ((unsigned long)GetGValue(c) << 8) |
                          (unsigned long)GetBValue(c);
                  cls = fb_merge(cls, fb_class_px(px[i]));
               }
               ReleaseDC(NULL, sdc);
            }
         }
         fb_note(&scr, "screen", cls, frames + 1, ms, in_window, px, S_OK);

         ++frames;
         if (in_window)
            ++measured;
      }
      if (GetTickCount() - t0 >= FR_COOP_MS)
         break;
      Sleep(FR_GAME_FRAME_MS);
   }
   if (have_ds0) {
      have_ds1 = fb_disp_state(mon, &ds1);
      if (have_ds1)
         fb_print_disp("window-end", &ds1);
   }

   printf("  fsblack: loop %u ms frames=%u judged=%u present_ok=%u present_fail=%u coop_not_ok=%u "
          "min_frames=%u warm_up_ms=%u\n",
          FR_COOP_MS, frames, measured, present_ok, present_fail, coop_bad, FB_MIN_FRAMES, FB_WARM_MS);
   test_result(present_fail == 0 && present_ok >= FB_MIN_FRAMES, "fb_loop");
   fb_judge(&src, "source", "fb_source");
   fb_judge(&fr, "front", "fb_front");
   fb_judge(&scr, "screen", "fb_screen");
   if (have_ds0 && have_ds1) {
      /* 内核驱动不再报扫描段填充计数（改用光圈口径）：这一项没有可判的读数，记 SKIP
         并写明原因。光圈字段已在上面的两行 disp_state 里打印，供人工对照。 */
      printf("  fsblack: SKIP fb_scanout reason=scanseg-fill-counter-retired (0xE03 reports the aperture now; "
             "flips=%llu)\n", (unsigned long long)(ds1.FlipCount - ds0.FlipCount));
   }
   test_skip("fb_scanout");

out:
   if (front)
      front->lpVtbl->Release(front);
   if (small_sys)
      small_sys->lpVtbl->Release(small_sys);
   if (small_rt)
      small_rt->lpVtbl->Release(small_rt);
   if (bb)
      bb->lpVtbl->Release(bb);
   if (rtt_s)
      rtt_s->lpVtbl->Release(rtt_s);
   if (rtt)
      rtt->lpVtbl->Release(rtt);
}

static LRESULT CALLBACK
fr_wndproc(HWND w, UINT m, WPARAM wp, LPARAM lp)
{
   return DefWindowProcA(w, m, wp, lp);
}

/* 窗口：客户区 640×480、可调边框；类背景刷是中灰，出现即与清屏同色。 */
static HBRUSH g_fr_brush; /* 类背景刷：窗口销毁后由调用方删除 */

/* 画面颜色：-fsblack 用深灰（防闪烁：残留的黑帧与它亮度差很小），其余 -fsreset 一族用中灰 */
static D3DCOLOR
fr_color(void)
{
   return g_fsblack ? (D3DCOLOR)FB_BG : (D3DCOLOR)FR_BG;
}

static void
fr_drop_brush(void)
{
   if (g_fr_brush) {
      DeleteObject(g_fr_brush);
      g_fr_brush = NULL;
   }
}

static HWND
make_fr_window(void)
{
   WNDCLASSA wc;
   RECT r;
   HWND w;
   memset(&wc, 0, sizeof(wc));
   wc.lpfnWndProc = fr_wndproc;
   wc.hInstance = GetModuleHandleA(NULL);
   {
      const D3DCOLOR c = fr_color();
      g_fr_brush = CreateSolidBrush(RGB((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF));
   }
   wc.hbrBackground = g_fr_brush;
   wc.lpszClassName = "gpu-win d3d9probe fsreset window";
   RegisterClassA(&wc); /* 重复注册失败没有关系：同名类已存在，CreateWindowExA 仍用它 */
   r.left = r.top = 0;
   r.right = (LONG)FR_WIN_W;
   r.bottom = (LONG)FR_WIN_H;
   AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
   w = CreateWindowExA(0, wc.lpszClassName, "d3d9probe -fsreset", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT,
                       CW_USEDEFAULT, r.right - r.left, r.bottom - r.top, NULL, NULL, wc.hInstance, NULL);
   if (w) {
      ShowWindow(w, SW_SHOW);
      UpdateWindow(w);
      GdiFlush();
      dwm_settle();
   }
   return w;
}

static void
run_fsreset(void)
{
   IDirect3D9 *d9 = NULL;
   IDirect3DDevice9 *dev = NULL;
   HWND w = NULL;
   D3DDISPLAYMODE dm;
   D3DPRESENT_PARAMETERS pp;
   D3DFORMAT fmt;
   D3DFORMAT bbfmt;
   UINT refresh = 0;
   HRESULT hr = E_FAIL;
   DWORD t0;
   HRESULT last = (HRESULT)0x7FFFFFFF;
   unsigned changes = 0;
   int all_ok = 1;
   int loop_ok = 0;
   RECT last_cr;
   int have_last_cr = 0;

   g_step = "fr_runtime";
   d9 = Direct3DCreate9(D3D_SDK_VERSION);
   hr = d9 ? S_OK : E_FAIL;
   printf("  fsreset: Direct3DCreate9 hr=0x%08lx d9=%p\n", (unsigned long)hr, (void *)d9);
   test_hr(SUCCEEDED(hr) && d9, "fr_runtime", hr);
   if (!d9) {
      test_skip("fr_window");
      test_skip("fr_create");
      test_skip("fr_reset");
      test_skip("fr_present");
      test_skip("fr_rect");
      test_skip("fr_coop");
      fr_skip_loop();
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }

   /* 桌面模式：全屏 Reset 的格式与刷新率按它取（内核只扫 32 位 RGB 两档，桌面是 16 位时
      改用同尺寸的 X8R8G8B8 模式表项）。 */
   g_step = "fr_displaymode";
   memset(&dm, 0, sizeof(dm));
   hr = d9->lpVtbl->GetAdapterDisplayMode(d9, g_adapter, &dm);
   printf("  fsreset: GetAdapterDisplayMode hr=0x%08lx %ux%u fmt=0x%08lx refresh=%u\n", (unsigned long)hr,
          dm.Width, dm.Height, (unsigned long)dm.Format, dm.RefreshRate);
   if (FAILED(hr) || dm.Width == 0 || dm.Height == 0) {
      printf("ERROR: -fsreset needs a valid adapter display mode (hr=0x%08lx)\n", (unsigned long)hr);
      test_skip("fr_window");
      test_skip("fr_create");
      test_skip("fr_reset");
      test_skip("fr_present");
      test_skip("fr_rect");
      test_skip("fr_coop");
      fr_skip_loop();
      d9->lpVtbl->Release(d9);
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }

   /* 内核只收 32 位 RGB 两档（docs/d3d9/present/fullscreen/README.md 的"主表面与
      扫描格式"）。桌面是 16 位格式时，在同尺寸的 X8R8G8B8 模式表项里找一档当全屏
      格式（与 -fs 的取法相同）；找不到就按桌面格式照试，失败由 fr_create/fr_reset
      记录。 */
   fmt = dm.Format;
   refresh = dm.RefreshRate;
   if (fmt != D3DFMT_X8R8G8B8 && fmt != D3DFMT_A8R8G8B8) {
      const UINT c8 = d9->lpVtbl->GetAdapterModeCount(d9, g_adapter, D3DFMT_X8R8G8B8);
      UINT i;
      for (i = 0; i < c8; i++) {
         D3DDISPLAYMODE m;
         memset(&m, 0, sizeof(m));
         if (SUCCEEDED(d9->lpVtbl->EnumAdapterModes(d9, g_adapter, D3DFMT_X8R8G8B8, i, &m)) &&
             m.Width == dm.Width && m.Height == dm.Height) {
            fmt = D3DFMT_X8R8G8B8;
            refresh = m.RefreshRate;
            break;
         }
      }
      printf("  fsreset: desktop fmt=0x%08lx is not 32-bit RGB; fullscreen fmt=0x%08lx refresh=%u listed=%s\n",
             (unsigned long)dm.Format, (unsigned long)fmt, refresh, i < c8 ? "yes" : "no");
   }
   /* 后备缓冲格式：-fsreset 与显示模式同格式；-fsgame 按游戏用 A8R8G8B8（全屏时显示模式仍是 fmt，
      带 Alpha 的后备缓冲配同色深的 X8R8G8B8 显示模式由运行时放行，CheckDeviceType 的读数见
      fr_print_game_info）。 */
   bbfmt = g_fsgame ? D3DFMT_A8R8G8B8 : fmt;
   if (g_fsgame)
      printf("  fsgame: backbuffer fmt=0x%08lx auto depth-stencil=D24S8 display fmt=0x%08lx\n",
             (unsigned long)bbfmt, (unsigned long)fmt);

   g_step = "fr_window";
   w = make_fr_window();
   if (!w)
      printf("ERROR: CreateWindowExA for the fsreset window failed gle=%lu\n", (unsigned long)GetLastError());
   test_result(w != NULL, "fr_window");
   if (!w) {
      test_skip("fr_create");
      test_skip("fr_reset");
      test_skip("fr_present");
      test_skip("fr_rect");
      test_skip("fr_coop");
      fr_skip_loop();
      fr_drop_brush();
      d9->lpVtbl->Release(d9);
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   fr_print_rect(w, "before-create");

   /* 第 1 步：窗口 640×480 建设备。用普通 D3D9 设备（不是 D3D9Ex），与 TrackMania 的
      Direct3DCreate9 + CreateDevice 同一条入口。 */
   g_step = "fr_create";
   memset(&pp, 0, sizeof(pp));
   pp.BackBufferWidth = FR_WIN_W;
   pp.BackBufferHeight = FR_WIN_H;
   pp.BackBufferFormat = bbfmt;
   pp.BackBufferCount = 1;
   pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
   pp.hDeviceWindow = w;
   pp.Windowed = TRUE;
   pp.EnableAutoDepthStencil = g_fsgame ? TRUE : FALSE;
   pp.AutoDepthStencilFormat = g_fsgame ? D3DFMT_D24S8 : D3DFMT_UNKNOWN;
   /* -fsblack 另按游戏的转储取三项：丢弃深度模板（运行时据此给深度面带 DiscardRenderTarget）、
      IMMEDIATE 呈现间隔、MIXED 顶点处理 */
   pp.Flags = g_fsblack ? (DWORD)D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL : 0u;
   pp.PresentationInterval = g_fsblack ? D3DPRESENT_INTERVAL_IMMEDIATE : D3DPRESENT_INTERVAL_DEFAULT;
   hr = d9->lpVtbl->CreateDevice(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                 g_fsblack ? (DWORD)D3DCREATE_MIXED_VERTEXPROCESSING
                                           : (DWORD)(D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE),
                                 &pp, &dev);
   printf("  fsreset: CreateDevice(HAL, windowed %ux%u fmt=0x%08lx) hr=0x%08lx dev=%p\n", FR_WIN_W, FR_WIN_H,
          (unsigned long)bbfmt, (unsigned long)hr, (void *)dev);
   test_hr(SUCCEEDED(hr) && dev, "fr_create", hr);
   if (!dev) {
      test_skip("fr_reset");
      test_skip("fr_present");
      test_skip("fr_rect");
      test_skip("fr_coop");
      fr_skip_loop();
      ShowWindow(w, SW_HIDE);
      DestroyWindow(w);
      fr_drop_brush();
      d9->lpVtbl->Release(d9);
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   fr_print_caps(dev, "windowed");
   fr_print_rect(w, "windowed");
   if (g_fsgame)
      fr_print_game_info(d9, dev, fmt);

   /* 第 2 步：Reset 到全屏 1920×1080。普通 D3D9 的 Reset 按 D3DPRESENT_PARAMETERS 取模式，
      不需要 D3DDISPLAYMODEEX（那是 D3D9Ex 的 CreateDeviceEx/ResetEx 才要的）。 */
   g_step = "fr_reset";
   memset(&pp, 0, sizeof(pp));
   pp.BackBufferWidth = FR_FS_W;
   pp.BackBufferHeight = FR_FS_H;
   pp.BackBufferFormat = bbfmt;
   pp.BackBufferCount = 1;
   pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
   pp.hDeviceWindow = w;
   pp.Windowed = FALSE;
   pp.EnableAutoDepthStencil = g_fsgame ? TRUE : FALSE;
   pp.AutoDepthStencilFormat = g_fsgame ? D3DFMT_D24S8 : D3DFMT_UNKNOWN;
   pp.FullScreen_RefreshRateInHz = refresh;
   pp.Flags = g_fsblack ? (DWORD)D3DPRESENTFLAG_DISCARD_DEPTHSTENCIL : 0u;
   pp.PresentationInterval = g_fsblack ? D3DPRESENT_INTERVAL_IMMEDIATE : D3DPRESENT_INTERVAL_DEFAULT;
   hr = dev->lpVtbl->Reset(dev, &pp);
   printf("  fsreset: Reset(fullscreen %ux%u@%u fmt=0x%08lx) hr=0x%08lx\n", FR_FS_W, FR_FS_H, refresh,
          (unsigned long)bbfmt, (unsigned long)hr);
   test_hr(SUCCEEDED(hr), "fr_reset", hr);
   fr_print_rect(w, "after-reset");
   fr_print_caps(dev, "fullscreen");

   /* 第 3 步：清一帧中灰并 Present。-fsreset 之后不再画，屏幕保持这一种颜色；-fsgame 清屏带深度与
      模板两项（游戏第一帧的 Clear 是 flags=0x7），之后按第 4 步的循环继续画同一中灰。 */
   g_step = "fr_present";
   if (SUCCEEDED(hr)) {
      const DWORD clear_flags =
         g_fsgame ? (DWORD)(D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL) : (DWORD)D3DCLEAR_TARGET;
      HRESULT h1 = dev->lpVtbl->Clear(dev, 0, NULL, clear_flags, fr_color(), 1.0f, 0);
      HRESULT h2 = SUCCEEDED(h1) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : h1;
      printf("  fsreset: Clear/Present hr=0x%08lx/0x%08lx color=0x%08lx\n", (unsigned long)h1,
             (unsigned long)h2, (unsigned long)fr_color());
      hr = h2;
   } else {
      hr = E_FAIL;
   }
   test_hr(SUCCEEDED(hr), "fr_present", hr);
   fr_print_rect(w, "after-present");

   /* 第 4 步：循环 TestCooperativeLevel 10 秒。每次返回值变化写一行；窗口矩形变了也写一行。
      判据 fr_coop：这 10 秒里每次都是 D3D_OK（全屏独占下失去焦点会回 D3DERR_DEVICELOST，
      这里不该出现）。-fsgame 改走 fr_game_loop：同样 10 秒，每帧还要清屏、Present 与事件查询，
      fr_coop 取该循环里 TestCooperativeLevel 的结果。-fsblack 改走 fb_loop（逐帧判黑帧，判据在里面写）。 */
   if (g_fsblack) {
      fb_loop(d9, dev, w, &all_ok);
   } else if (g_fsgame) {
      g_step = "fr_loop";
      loop_ok = fr_game_loop(dev, w, &all_ok);
   } else {
      g_step = "fr_coop";
      t0 = GetTickCount();
      for (;;) {
         MSG m;
         HRESULT hc;
         RECT cr;
         while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
         }
         hc = dev->lpVtbl->TestCooperativeLevel(dev);
         if (hc != last) {
            printf("  fsreset: TestCooperativeLevel=0x%08lx at %lu ms (change #%u)\n", (unsigned long)hc,
                   (unsigned long)(GetTickCount() - t0), changes + 1);
            last = hc;
            ++changes;
         }
         if (hc != D3D_OK)
            all_ok = 0;
         if (GetClientRect(w, &cr) &&
             (!have_last_cr || cr.right != last_cr.right || cr.bottom != last_cr.bottom)) {
            printf("  fsreset: client rect %ldx%ld at %lu ms\n", (long)(cr.right - cr.left),
                   (long)(cr.bottom - cr.top), (unsigned long)(GetTickCount() - t0));
            last_cr = cr;
            have_last_cr = 1;
         }
         if (GetTickCount() - t0 >= FR_COOP_MS)
            break;
         Sleep(FR_POLL_MS);
      }
      printf("  fsreset: TestCooperativeLevel observed %u change(s) in %u ms, final=0x%08lx\n", changes, FR_COOP_MS,
             (unsigned long)last);
   }

   /* fr_rect：Reset 后客户区是 1920×1080（全屏窗口由运行时改尺寸；没改说明运行时没进全屏）。
      判据看客户区：全屏窗口去掉边框后窗口矩形与客户区相同，探针同时打印两者（见 fr_print_rect）。 */
   {
      RECT cr;
      int ok;
      memset(&cr, 0, sizeof(cr));
      ok = GetClientRect(w, &cr) && (UINT)(cr.right - cr.left) == FR_FS_W &&
           (UINT)(cr.bottom - cr.top) == FR_FS_H;
      printf("  fsreset: final client rect %ldx%ld want=%ux%u match=%s\n", (long)(cr.right - cr.left),
             (long)(cr.bottom - cr.top), FR_FS_W, FR_FS_H, ok ? "yes" : "no");
      test_result(ok, "fr_rect");
   }
   test_result(all_ok, "fr_coop");
   if (g_fsgame && !g_fsblack)
      test_result(loop_ok, "fr_loop");

   /* 收尾：释放设备（运行时还原桌面模式），销毁窗口。最后一帧仍是中灰，没有别的颜色。 */
   g_step = "fr_exit";
   dev->lpVtbl->Release(dev);
   dev = NULL;
   ShowWindow(w, SW_HIDE);
   DestroyWindow(w);
   w = NULL;
   fr_drop_brush();
   {
      const UINT n = d9->lpVtbl->GetAdapterCount(d9);
      d9->lpVtbl->Release(d9);
      list_modules();
      result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
   }
}

/* ---- -removed：设备移除后各调用的返回码；不显示画面 ----------------------------------------
 * 用法：先在会话 1 起本模式（隐藏焦点窗口、不调交到可见窗口的 Present），它在 -rmwait 的窗口里
 * 每次轮询先提交一次需要 GPU 执行并等待完成的离屏操作（离屏渲染目标 ColorFill，事件查询
 * Issue(END) 后带 D3DGETDATA_FLUSH 轮询 GetData 到完成），再查 CheckDeviceState；由外部
 * 触发 GPU 引擎复位后，离屏操作的回调先于 CheckDeviceState 收到移除码。等到位后逐个调用设备入口并
 * 打印返回码，只判 CheckDeviceState 与 ColorFill 之后带 D3DGETDATA_FLUSH 的 GetData 必须回设备
 * 已走一类，其余只记录；进程不崩、不挂起。电脑上的 -warp/-9on12 没有移除触发，窗口到点后记 SKIP。
 */
#define RM_POLL_MS 200u /* 等待窗口里的轮询间隔：每轮做一次离屏操作加一次 CheckDeviceState */
#define RM_OP_W 64u /* 离屏渲染目标的尺寸：只需要让一次 ColorFill 到达驱动，取最小可用的 64x64 */
#define RM_OP_H 64u
#define RM_OP_POLL_MS 5000u /* 事件查询等完成的单次上限：GPU 无响应时按超时收，不拖过看门狗 */

/* 设备已移除/已丢失一类返回码：D3DERR_DEVICEREMOVED/DEVICELOST/DEVICENOTRESET/DEVICEHUNG/
   DRIVERINTERNALERROR（shared/d3d9.h 的 MAKE_D3DHRESULT 码表）。D3DDDIERR_DEVICEREMOVED 与
   D3DERR_DEVICEREMOVED 同为 0x88760870：_FACD3DDDI 与 _FACD3D 都取 0x876（um/d3dumddi.h）。 */
static int
rm_gone_code(HRESULT hr)
{
   return hr == D3DERR_DEVICEREMOVED || hr == D3DERR_DEVICELOST || hr == D3DERR_DEVICENOTRESET ||
          hr == D3DERR_DEVICEHUNG || hr == D3DERR_DRIVERINTERNALERROR;
}

static void
rm_skip_rest(void)
{
   test_skip("rm_alive");
   test_skip("rm_removed");
   test_skip("rm_calls");
}

static void
run_removed(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DSurface9 *rt_op = NULL; /* 等待期间离屏操作的目标表面 */
   IDirect3DSurface9 *sys = NULL;   /* 读回用的系统内存表面：设备已走后试一次 GetRenderTargetData */
   IDirect3DQuery9 *evq = NULL;     /* 等待期间等 GPU 完成的事件查询 */
   D3DPRESENT_PARAMETERS pp;
   HRESULT hr = E_FAIL, hs = S_OK, hc = S_OK;
   HRESULT h_fill = S_OK, h_issue = S_OK, h_get = S_FALSE;
   HRESULT h_create = S_OK, h_create_sys = S_OK;
   HRESULT first_gone_hr = S_OK;
   DWORD t0, elapsed = 0;
   int removed = 0;
   int op_ok = 0;
   const char *first_gone = NULL;

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("rm_window");
      rm_skip_rest();
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  removed: %u adapters, running on adapter %u only\n", n, g_adapter);

   /* 隐藏焦点窗口：-removed 不显示任何画面（CreateDeviceEx 必须给焦点窗口） */
   g_step = "rm_window";
   w = make_focus_window();
   if (!w)
      printf("ERROR: CreateWindowExA for the focus window failed gle=%lu\n", (unsigned long)GetLastError());
   memset(&pp, 0, sizeof(pp));
   pp.Windowed = TRUE;
   pp.SwapEffect = D3DSWAPEFFECT_COPY;
   pp.BackBufferCount = 1;
   pp.BackBufferFormat = D3DFMT_UNKNOWN;
   pp.hDeviceWindow = w;
   hr = w ? d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                       D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev)
          : E_HANDLE;
   printf("  adapter[%u]: CreateDeviceEx(HAL, copy, hidden) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr, (void *)dev);
   test_hr(SUCCEEDED(hr) && dev, "rm_window", hr);
   if (!dev) {
      rm_skip_rest();
      if (w)
         DestroyWindow(w);
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 一次性建等待期间要用的离屏渲染目标与事件查询。任一创建失败时输出一行 ERROR（对象与返回码），
      等待退化为只查 CheckDeviceState（轮询行里该操作的位置输出创建失败的返回码），不许因此崩
      进程或挂起 */
   h_create = dev->lpVtbl->CreateRenderTarget(dev, RM_OP_W, RM_OP_H, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0,
                                              FALSE, &rt_op, NULL);
   if (FAILED(h_create) || !rt_op) {
      printf("ERROR: CreateRenderTarget %ux%u A8R8G8B8 RENDERTARGET DEFAULT for the wait poll failed "
             "hr=0x%08lx surf=%p\n",
             RM_OP_W, RM_OP_H, (unsigned long)h_create, (void *)rt_op);
   } else {
      h_create = dev->lpVtbl->CreateQuery(dev, D3DQUERYTYPE_EVENT, &evq);
      if (FAILED(h_create) || !evq)
         printf("ERROR: CreateQuery(D3DQUERYTYPE_EVENT) for the wait poll failed hr=0x%08lx query=%p\n",
                (unsigned long)h_create, (void *)evq);
   }
   op_ok = (rt_op != NULL) && (evq != NULL);

   /* 读回用的系统内存表面：设备已走后调一次 GetRenderTargetData，看读回还能不能成功。
      GetRenderTargetData 的文档只写"设备丢失时允许失败"，不是必须报错，所以只记录不判定 */
   h_create_sys = dev->lpVtbl->CreateOffscreenPlainSurface(dev, RM_OP_W, RM_OP_H, D3DFMT_A8R8G8B8,
                                                           D3DPOOL_SYSTEMMEM, &sys, NULL);
   if (FAILED(h_create_sys) || !sys)
      printf("ERROR: CreateOffscreenPlainSurface %ux%u A8R8G8B8 SYSTEMMEM for GetRenderTargetData failed "
             "hr=0x%08lx surf=%p\n",
             RM_OP_W, RM_OP_H, (unsigned long)h_create_sys, (void *)sys);

   /* 移除之前设备应当是活的（记录移除前的状态码，判据是移除后的） */
   g_step = "rm_alive";
   hs = dev->lpVtbl->CheckDeviceState(dev, w);
   hc = dev->lpVtbl->TestCooperativeLevel(dev);
   printf("  removed: baseline CheckDeviceState=0x%08lx TestCooperativeLevel=0x%08lx (want S_OK before the reset)\n",
          (unsigned long)hs, (unsigned long)hc);
   test_result(hs == S_OK && hc == S_OK, "rm_alive");

   /* 等设备被移除：由外部触发一次 GPU 引擎复位。
      CheckDeviceState 与 TestCooperativeLevel 由运行时处理、不产生 DDI 回调；运行时可以早于
      驱动的任何入口失败认出移除（开发板实测拆除前没有任何入口失败行，驱动第一次见到
      STATUS_DEVICE_REMOVED 是在拆除的 unlock2 上），认知来自运行时自己的内核调用（查询完成
      等待一类），不经本驱动的入口。探针等待期不提交时运行时没有这样的内核调用可等，
      CheckDeviceState 一直回 S_OK（开发板实测：探针等待期无提交，CheckDeviceState 60 秒保持
      S_OK，同一时刻 dwm 等进程的驱动日志有 unlock2 returned STATUS_DEVICE_REMOVED (0xC00002B6)）。
      因此每次轮询先提交一次需要 GPU 执行并等待完成的离屏操作：对离屏渲染目标 ColorFill（直接填
      该表面，不动设备的渲染目标绑定，GetRenderTarget 的语义不变），再对事件查询 Issue(END) 并带
      D3DGETDATA_FLUSH 轮询 GetData 到完成，让运行时自己的内核调用有机会先见到移除；运行时认出
      移除后不再把调用交给驱动，按调用族自己返回失败码。不向可见窗口 Present，不出画面。 */
   g_step = "rm_wait";
   printf("  removed: waiting up to %lu ms for device removal; each poll submits ColorFill + event query, "
          "then CheckDeviceState; trigger the GPU engine reset now\n",
          (unsigned long)g_rmwait_ms);
   t0 = GetTickCount();
   if (hs == D3DERR_DEVICEREMOVED) {
      removed = 1;
      first_gone = "CheckDeviceState";
      first_gone_hr = hs;
   }
   while (!removed && GetTickCount() - t0 < g_rmwait_ms) {
      MSG m;
      DWORD qt0;
      while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
         TranslateMessage(&m);
         DispatchMessageA(&m);
      }
      if (op_ok) {
         h_fill = dev->lpVtbl->ColorFill(dev, rt_op, NULL, D3DCOLOR_ARGB(255, 64, 64, 64));
         h_issue = evq->lpVtbl->Issue(evq, D3DISSUE_END);
         /* 带轮询等 GPU 执行完成：S_OK 是完成，S_FALSE 是未完成继续等；其它失败码照记。
            上限 RM_OP_POLL_MS，防止 GPU 无响应时单次轮询拖过看门狗 */
         qt0 = GetTickCount();
         for (;;) {
            h_get = evq->lpVtbl->GetData(evq, NULL, 0, D3DGETDATA_FLUSH);
            if (h_get != S_FALSE)
               break;
            if (GetTickCount() - qt0 > RM_OP_POLL_MS)
               break;
            Sleep(1);
         }
      }
      hs = dev->lpVtbl->CheckDeviceState(dev, w);
      elapsed = GetTickCount() - t0;
      if (op_ok)
         printf("  removed: t=%lu ms ColorFill=0x%08lx Issue=0x%08lx GetData=0x%08lx CheckDeviceState=0x%08lx\n",
                (unsigned long)elapsed, (unsigned long)h_fill, (unsigned long)h_issue, (unsigned long)h_get,
                (unsigned long)hs);
      else
         printf("  removed: t=%lu ms offscreen=create-failed hr=0x%08lx CheckDeviceState=0x%08lx\n",
                (unsigned long)elapsed, (unsigned long)h_create, (unsigned long)hs);
      /* 第一个报移除的调用：提交与查询先于 CheckDeviceState 到驱动，可能先观察到移除 */
      if (rm_gone_code(h_fill)) {
         first_gone = "ColorFill";
         first_gone_hr = h_fill;
         removed = 1;
      } else if (rm_gone_code(h_issue)) {
         first_gone = "event Issue";
         first_gone_hr = h_issue;
         removed = 1;
      } else if (rm_gone_code(h_get)) {
         first_gone = "event GetData";
         first_gone_hr = h_get;
         removed = 1;
      } else if (rm_gone_code(hs)) {
         first_gone = "CheckDeviceState";
         first_gone_hr = hs;
         removed = 1;
      }
      if (removed)
         break;
      Sleep(RM_POLL_MS);
   }
   g_step = "rm_removed";
   printf("  removed: CheckDeviceState=0x%08lx after %lu ms (want D3DERR_DEVICEREMOVED=0x%08lx)\n",
          (unsigned long)hs, (unsigned long)elapsed, (unsigned long)D3DERR_DEVICEREMOVED);
   if (first_gone)
      printf("  removed: first gone-class code from %s=0x%08lx; the CheckDeviceState after it is 0x%08lx\n",
             first_gone, (unsigned long)first_gone_hr, (unsigned long)hs);
   /* 判据以 CheckDeviceState 为准：运行时把移除记成终态后它才回设备已走一类。离屏操作报移除而
      CheckDeviceState 仍 S_OK 时判 FAIL，两个值原样打印——这是要上报的事实，不改判法掩盖 */
   if (removed && rm_gone_code(hs)) {
      test_result(1, "rm_removed");
   } else if (removed) {
      printf("  removed: FAIL rm_removed: gone-class code 0x%08lx from %s but CheckDeviceState=0x%08lx "
             "(want a gone-class code)\n",
             (unsigned long)first_gone_hr, first_gone, (unsigned long)hs);
      test_result(0, "rm_removed");
   } else {
      printf("  removed: SKIP rm_removed reason=no-device-removal-within-%lu-ms (the PC WARP/-9on12 path has "
             "no removal trigger)\n",
             (unsigned long)g_rmwait_ms);
      test_skip("rm_removed");
   }

   /* 移除后各入口的返回码：全部打印，只判两项。
      - CheckDeviceState：D3D9Ex 的设备状态查询，文档的返回值含 D3DERR_DEVICEHUNG 与
        D3DERR_DEVICEREMOVED（d3d9.h 的 IDirect3DDevice9Ex::CheckDeviceState），必须回设备已走一类。
      - ColorFill 之后新发一次事件查询、带 D3DGETDATA_FLUSH 的 GetData：必须失败。运行时认出移除后
        不再把查询送进驱动，按调用自己回码：开发板实测整卡复位后查询一族（ColorFill、Issue、
        GetData、GetRenderTargetData、Reset）是 D3DERR_INVALIDCALL（0x8876086c，shared/d3d9.h 的
        MAKE_D3DHRESULT(2156)），Present 与 CheckDeviceState 是 D3DERR_DEVICEHUNG（0x88760874，
        按 OS 的复位原因分类）。驱动先于运行时知道时，本驱动的门回 D3DDDIERR_DEVICEREMOVED
        （um/d3dumddi.h 的 MAKE_D3DDDIHRESULT(2160)），运行时折成同值的应用码。运行时自答的码
        不经过驱动，"设备已走一类"的要求满足不了；S_OK/S_FALSE 说明查询还报告"能完成"，与
        "设备已走后查询永远不会回 S_OK"（docs/d3d9/present/device-lost/README.md 的"设备已走后应用侧各调用的返回值"一节）矛盾，记 FAIL。
      其余调用只记录，不计入判定：TestCooperativeLevel 在 9Ex 恒回 S_OK；BeginScene、EndScene、
      Clear、SetRenderState、CreateTexture、GetRenderTarget 开发板实测都是 S_OK（运行时缓冲或缓存，
      不再进驱动）；Present 在隐藏窗口上可能先回 S_PRESENT_OCCLUDED；GetRenderTargetData 的文档
      只写"允许失败"；Reset 在挂起状态是恢复手段。判定项不满足时记 FAIL，把调用名与返回码原样打印。 */
   g_step = "rm_calls";
   if (removed) {
      IDirect3DTexture9 *tex = NULL;
      IDirect3DSurface9 *rt = NULL;
      HRESULT h_coop, h_begin, h_clear, h_rs, h_tex, h_getrt, h_end, h_present, h_reset;
      HRESULT h_rm_state, h_rm_fill = S_OK, h_rm_issue = S_OK, h_rm_get = S_FALSE, h_rm_grtd = E_FAIL;
      DWORD qt0;
      int judged_ok, no_op;
      h_coop = dev->lpVtbl->TestCooperativeLevel(dev);
      h_begin = dev->lpVtbl->BeginScene(dev);
      h_clear = dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(128, 128, 128), 1.0f, 0);
      h_rs = dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
      h_tex = dev->lpVtbl->CreateTexture(dev, 4, 4, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT, &tex, NULL);
      h_getrt = dev->lpVtbl->GetRenderTarget(dev, 0, &rt);
      h_end = dev->lpVtbl->EndScene(dev);
      h_present = dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL);
      h_reset = dev->lpVtbl->Reset(dev, &pp);

      /* 判定项：对离屏渲染目标 ColorFill，再新发一次事件查询并带 FLUSH 取数据。设备已走时这一次
         GetData 必须失败（运行时认出移除后自答失败码，驱动先知道时回设备已走一类）；轮询上限
         5 秒，防止 GPU 无响应时拖过看门狗 */
      no_op = !op_ok;
      if (op_ok) {
         h_rm_fill = dev->lpVtbl->ColorFill(dev, rt_op, NULL, D3DCOLOR_ARGB(255, 96, 96, 96));
         h_rm_issue = evq->lpVtbl->Issue(evq, D3DISSUE_END);
         qt0 = GetTickCount();
         for (;;) {
            h_rm_get = evq->lpVtbl->GetData(evq, NULL, 0, D3DGETDATA_FLUSH);
            if (h_rm_get != S_FALSE)
               break;
            if (GetTickCount() - qt0 > RM_OP_POLL_MS)
               break;
            Sleep(1);
         }
      }
      /* 记录项：把离屏渲染目标拷到系统内存表面，看设备已走后读回还能不能成功 */
      if (sys && rt_op)
         h_rm_grtd = dev->lpVtbl->GetRenderTargetData(dev, rt_op, sys);
      /* 再查一次状态：前面的调用若让运行时改了状态，取最新的值 */
      h_rm_state = dev->lpVtbl->CheckDeviceState(dev, w);

      printf("  removed: CheckDeviceState=0x%08lx TestCooperativeLevel=0x%08lx BeginScene=0x%08lx Clear=0x%08lx "
             "EndScene=0x%08lx\n",
             (unsigned long)h_rm_state, (unsigned long)h_coop, (unsigned long)h_begin, (unsigned long)h_clear,
             (unsigned long)h_end);
      /* 没调用的项打印 not-called：这些项没有本次调用的返回码，不能把初值当结果读 */
      if (op_ok)
         printf("  removed: ColorFill=0x%08lx Issue=0x%08lx GetData(FLUSH)=0x%08lx", (unsigned long)h_rm_fill,
                (unsigned long)h_rm_issue, (unsigned long)h_rm_get);
      else
         printf("  removed: ColorFill=not-called Issue=not-called GetData(FLUSH)=not-called");
      if (sys && rt_op)
         printf(" GetRenderTargetData=0x%08lx\n", (unsigned long)h_rm_grtd);
      else
         printf(" GetRenderTargetData=not-called\n");
      printf("  removed: SetRenderState=0x%08lx CreateTexture=0x%08lx GetRenderTarget=0x%08lx Present=0x%08lx "
             "Reset=0x%08lx\n",
             (unsigned long)h_rs, (unsigned long)h_tex, (unsigned long)h_getrt, (unsigned long)h_present,
             (unsigned long)h_reset);
      printf("  removed: judged CheckDeviceState (gone-class) and GetData(D3DGETDATA_FLUSH) (must fail); S_OK from "
             "the other calls is not a failure\n");

      judged_ok = rm_gone_code(h_rm_state) && !no_op && FAILED(h_rm_get);
      if (!rm_gone_code(h_rm_state))
         printf("  removed: FAIL rm_calls: CheckDeviceState=0x%08lx (want a gone-class code)\n",
                (unsigned long)h_rm_state);
      if (no_op)
         printf("  removed: FAIL rm_calls: the offscreen ColorFill + GetData(D3DGETDATA_FLUSH) call could not be "
                "run, create hr=0x%08lx (rt_op=%p evq=%p)\n",
                (unsigned long)h_create, (void *)rt_op, (void *)evq);
      else if (!FAILED(h_rm_get))
         printf("  removed: FAIL rm_calls: GetData(D3DGETDATA_FLUSH)=0x%08lx after ColorFill on the offscreen "
                "render target (want a failure; S_OK/S_FALSE mean the query still reports completion)\n",
                (unsigned long)h_rm_get);
      if (!judged_ok)
         printf("  removed: gone-class = DEVICEREMOVED 0x%08lx / DEVICELOST 0x%08lx / DEVICENOTRESET 0x%08lx / "
                "DEVICEHUNG 0x%08lx / DRIVERINTERNALERROR 0x%08lx\n",
                (unsigned long)D3DERR_DEVICEREMOVED, (unsigned long)D3DERR_DEVICELOST,
                (unsigned long)D3DERR_DEVICENOTRESET, (unsigned long)D3DERR_DEVICEHUNG,
                (unsigned long)D3DERR_DRIVERINTERNALERROR);
      test_result(judged_ok, "rm_calls");
      if (rt)
         rt->lpVtbl->Release(rt);
      if (tex)
         tex->lpVtbl->Release(tex);
   } else {
      test_skip("rm_calls");
   }

   if (evq)
      evq->lpVtbl->Release(evq);
   if (rt_op)
      rt_op->lpVtbl->Release(rt_op);
   if (sys)
      sys->lpVtbl->Release(sys);
   dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -usermem：程序把自己的内存交给 D3D9 建 SYSTEMMEM 资源 ---------------------------------------------
   D3D9Ex 允许 CreateTexture / CreateOffscreenPlainSurface 在 D3DPOOL_SYSTEMMEM 下把 pSharedHandle 当作程序
   内存的指针，资源的存储就是这块内存；限制是单层、行距等于宽度乘每像素字节数、内存在资源释放之前不得
   释放（https://learn.microsoft.com/en-us/windows/win32/direct3d9/dx9lh 的 "Texture Creation in System
   Memory"）。运行时以 CreateResource2 的 Flags2.UserMemory 交给驱动。WPF 用平面表面的形态把软件栅格化的
   位图交给 D3D9。这里不出画面（隐藏焦点窗口），每项写入程序内存后经 GPU 走一圈再读回程序内存逐像素比对。
   宽取奇数 37：行距 148 字节，不是 4 以外任何常见对齐的倍数，驱动用自己的对齐行距会错位。末行之后留
   守卫字节，读回写过界时能查出。 */
#define UM_W 37u
#define UM_H 5u
#define UM_PITCH (UM_W * 4u)
#define UM_SPAN (UM_PITCH * UM_H)
#define UM_GUARD 64u
#define UM_GUARD_BYTE 0xcdu

static uint32_t
um_pixel(unsigned x, unsigned y, unsigned salt)
{
   return 0xff000000u | ((uint32_t)(salt & 0xffu) << 16) | ((uint32_t)(y & 0xffu) << 8) | (uint32_t)(x & 0xffu);
}

/* 按程序自己的行距写一张图（salt 区分各项），末行之后的守卫字节置为固定值 */
static void
um_fill(unsigned char *mem, unsigned salt)
{
   for (unsigned y = 0; y < UM_H; y++)
      for (unsigned x = 0; x < UM_W; x++) {
         const uint32_t v = um_pixel(x, y, salt);
         memcpy(mem + (size_t)y * UM_PITCH + (size_t)x * 4u, &v, 4);
      }
   memset(mem + UM_SPAN, UM_GUARD_BYTE, UM_GUARD);
}

/* 逐像素比对；失败时 why 写第一个坏像素（坐标、读到、期望）或第一个被改的守卫字节 */
static int
um_check(const unsigned char *mem, unsigned salt, char *why, size_t whysz)
{
   for (unsigned y = 0; y < UM_H; y++)
      for (unsigned x = 0; x < UM_W; x++) {
         uint32_t v;
         memcpy(&v, mem + (size_t)y * UM_PITCH + (size_t)x * 4u, 4);
         if (v != um_pixel(x, y, salt)) {
            snprintf(why, whysz, "pixel (%u,%u) got 0x%08lx want 0x%08lx", x, y, (unsigned long)v,
                     (unsigned long)um_pixel(x, y, salt));
            return 0;
         }
      }
   for (unsigned i = 0; i < UM_GUARD; i++)
      if (mem[UM_SPAN + i] != UM_GUARD_BYTE) {
         snprintf(why, whysz, "guard byte %u after the last row changed to 0x%02x", i, mem[UM_SPAN + i]);
         return 0;
      }
   why[0] = 0;
   return 1;
}

/* 读回目标是用户内存表面时，程序要先 LockRect 再读：GetRenderTargetData 返回时数据不一定已经落进程序
   内存，Lock 是同步点（电脑上 NVIDIA 驱动实测：返回后直接读、等 200 ms 再读都还是旧值，LockRect(只读)
   之后才是新值）。这里 LockRect(只读)、Unlock 之后按程序自己的行距直接比对程序内存；Lock 交回的指针
   是不是程序内存只记录（驱动可以另给一份映射）。 */
static int
um_readback_check(IDirect3DSurface9 *dst, const unsigned char *mem, unsigned salt, const char *tag, char *why,
                  size_t whysz)
{
   D3DLOCKED_RECT lr;
   memset(&lr, 0, sizeof(lr));
   const HRESULT hl = dst->lpVtbl->LockRect(dst, &lr, NULL, D3DLOCK_READONLY);
   if (FAILED(hl)) {
      snprintf(why, whysz, "LockRect(READONLY) on the readback surface hr=0x%08lx", (unsigned long)hl);
      return 0;
   }
   dst->lpVtbl->UnlockRect(dst);
   printf("  usermem: %s readback LockRect(READONLY) pBits=%s pitch=%ld\n", tag,
          lr.pBits == (const void *)mem ? "application-memory" : "other", (long)lr.Pitch);
   return um_check(mem, salt, why, whysz);
}

static void
um_skip_rest(void)
{
   test_skip("um_create");
   test_skip("um_surface");
   test_skip("um_live");
   test_skip("um_lock");
   test_skip("um_texture");
}

static void
run_usermem(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DSurface9 *src = NULL, *dst = NULL, *rt = NULL, *dsurf = NULL;
   IDirect3DTexture9 *stex = NULL, *dtex = NULL;
   /* 三块程序内存：拷贝源平面表面、读回目标平面表面、源纹理。末尾留守卫字节 */
   static unsigned char src_mem[UM_SPAN + UM_GUARD], dst_mem[UM_SPAN + UM_GUARD], tex_mem[UM_SPAN + UM_GUARD];
   D3DPRESENT_PARAMETERS pp;
   HRESULT hr = E_FAIL, hs = E_FAIL, hd = E_FAIL, hr_rt = E_FAIL, ht = E_FAIL, htd = E_FAIL;
   char why[160];

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("um_window");
      um_skip_rest();
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  usermem: %u adapters, running on adapter %u only\n", n, g_adapter);

   g_step = "um_window";
   w = make_focus_window();
   if (!w)
      printf("ERROR: CreateWindowExA for the focus window failed gle=%lu\n", (unsigned long)GetLastError());
   memset(&pp, 0, sizeof(pp));
   pp.Windowed = TRUE;
   pp.SwapEffect = D3DSWAPEFFECT_COPY;
   pp.BackBufferCount = 1;
   pp.BackBufferFormat = D3DFMT_UNKNOWN;
   pp.hDeviceWindow = w;
   hr = w ? d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                       D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev)
          : E_HANDLE;
   printf("  adapter[%u]: CreateDeviceEx(HAL, copy, hidden) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr,
          (void *)dev);
   test_hr(SUCCEEDED(hr) && dev, "um_window", hr);
   if (!dev) {
      um_skip_rest();
      if (w)
         DestroyWindow(w);
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 建资源：两个用户内存平面表面、一个普通渲染目标（GPU 侧的中转） */
   g_step = "um_create";
   memset(src_mem, 0, sizeof(src_mem));
   memset(dst_mem, 0, sizeof(dst_mem));
   {
      HANDLE hsrc = (HANDLE)src_mem, hdst = (HANDLE)dst_mem;
      hs = dev->lpVtbl->CreateOffscreenPlainSurface(dev, UM_W, UM_H, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &src,
                                                    &hsrc);
      hd = dev->lpVtbl->CreateOffscreenPlainSurface(dev, UM_W, UM_H, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &dst,
                                                    &hdst);
   }
   hr_rt = dev->lpVtbl->CreateRenderTarget(dev, UM_W, UM_H, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt,
                                           NULL);
   printf("  usermem: %ux%u A8R8G8B8 SYSTEMMEM user-memory plain surfaces pitch=%u: src hr=0x%08lx dst "
          "hr=0x%08lx; render target hr=0x%08lx\n",
          UM_W, UM_H, UM_PITCH, (unsigned long)hs, (unsigned long)hd, (unsigned long)hr_rt);
   test_hr(SUCCEEDED(hs) && SUCCEEDED(hd) && SUCCEEDED(hr_rt) && src && dst && rt, "um_create",
           FAILED(hs) ? hs : (FAILED(hd) ? hd : hr_rt));

   if (src && dst && rt) {
      /* 1. 程序写源内存 -> UpdateSurface 进渲染目标 -> GetRenderTargetData 写回目标内存 */
      g_step = "um_surface";
      um_fill(src_mem, 1);
      memset(dst_mem, 0, UM_SPAN);
      memset(dst_mem + UM_SPAN, UM_GUARD_BYTE, UM_GUARD);
      hr = dev->lpVtbl->UpdateSurface(dev, src, NULL, rt, NULL);
      HRESULT hg = SUCCEEDED(hr) ? dev->lpVtbl->GetRenderTargetData(dev, rt, dst) : E_FAIL;
      int ok = SUCCEEDED(hr) && SUCCEEDED(hg) && um_readback_check(dst, dst_mem, 1, "um_surface", why, sizeof(why));
      printf("  usermem: um_surface UpdateSurface hr=0x%08lx GetRenderTargetData hr=0x%08lx%s%s\n",
             (unsigned long)hr, (unsigned long)hg, ok ? "" : " ", ok ? "" : why);
      test_hr(ok, "um_surface", FAILED(hr) ? hr : hg);

      /* 2. 建好之后程序直接改源内存（不经 Lock），再拷一次：驱动必须现读这块内存，不能用建资源时的副本 */
      g_step = "um_live";
      um_fill(src_mem, 2);
      memset(dst_mem, 0, UM_SPAN);
      hr = dev->lpVtbl->UpdateSurface(dev, src, NULL, rt, NULL);
      hg = SUCCEEDED(hr) ? dev->lpVtbl->GetRenderTargetData(dev, rt, dst) : E_FAIL;
      ok = SUCCEEDED(hr) && SUCCEEDED(hg) && um_readback_check(dst, dst_mem, 2, "um_live", why, sizeof(why));
      printf("  usermem: um_live UpdateSurface hr=0x%08lx GetRenderTargetData hr=0x%08lx%s%s\n",
             (unsigned long)hr, (unsigned long)hg, ok ? "" : " ", ok ? "" : why);
      test_hr(ok, "um_live", FAILED(hr) ? hr : hg);

      /* 3. LockRect 读到的就是程序内存的内容，经 Lock 写入的值落在程序内存里 */
      g_step = "um_lock";
      D3DLOCKED_RECT lr;
      memset(&lr, 0, sizeof(lr));
      hr = src->lpVtbl->LockRect(src, &lr, NULL, 0);
      ok = 0;
      if (SUCCEEDED(hr) && lr.pBits) {
         const int read_ok = (unsigned)lr.Pitch >= UM_W * 4u;
         uint32_t first = 0;
         if (read_ok)
            memcpy(&first, (const unsigned char *)lr.pBits + (size_t)(UM_H - 1) * (unsigned)lr.Pitch + 4u, 4);
         for (unsigned y = 0; read_ok && y < UM_H; y++)
            for (unsigned x = 0; x < UM_W; x++) {
               const uint32_t v = um_pixel(x, y, 4);
               memcpy((unsigned char *)lr.pBits + (size_t)y * (unsigned)lr.Pitch + (size_t)x * 4u, &v, 4);
            }
         src->lpVtbl->UnlockRect(src);
         printf("  usermem: um_lock pBits=%s pitch=%ld read (1,%u)=0x%08lx want 0x%08lx\n",
                lr.pBits == (void *)src_mem ? "application-memory" : "other", (long)lr.Pitch, UM_H - 1,
                (unsigned long)first, (unsigned long)um_pixel(1, UM_H - 1, 2));
         ok = read_ok && first == um_pixel(1, UM_H - 1, 2) && um_check(src_mem, 4, why, sizeof(why));
         if (!ok && why[0])
            printf("  usermem: um_lock application memory after Unlock: %s\n", why);
      } else {
         printf("  usermem: um_lock LockRect hr=0x%08lx pBits=%p\n", (unsigned long)hr, lr.pBits);
      }
      test_hr(ok, "um_lock", hr);

      /* 4. 用户内存纹理：UpdateTexture 进默认池渲染目标纹理，再读回到目标平面表面 */
      g_step = "um_texture";
      {
         HANDLE htex = (HANDLE)tex_mem;
         memset(tex_mem, 0, sizeof(tex_mem));
         ht = dev->lpVtbl->CreateTexture(dev, UM_W, UM_H, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &stex, &htex);
      }
      htd = dev->lpVtbl->CreateTexture(dev, UM_W, UM_H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8,
                                       D3DPOOL_DEFAULT, &dtex, NULL);
      hr = E_FAIL;
      hg = E_FAIL;
      ok = 0;
      if (stex && dtex) {
         um_fill(tex_mem, 3);
         memset(dst_mem, 0, UM_SPAN);
         hr = dev->lpVtbl->UpdateTexture(dev, (IDirect3DBaseTexture9 *)stex, (IDirect3DBaseTexture9 *)dtex);
         if (SUCCEEDED(hr))
            hr = dtex->lpVtbl->GetSurfaceLevel(dtex, 0, &dsurf);
         if (SUCCEEDED(hr) && dsurf)
            hg = dev->lpVtbl->GetRenderTargetData(dev, dsurf, dst);
         ok = SUCCEEDED(hr) && SUCCEEDED(hg) && um_readback_check(dst, dst_mem, 3, "um_texture", why, sizeof(why));
      } else {
         snprintf(why, sizeof(why), "texture create failed");
      }
      printf("  usermem: um_texture CreateTexture(user memory) hr=0x%08lx CreateTexture(RT) hr=0x%08lx "
             "UpdateTexture/GetSurfaceLevel hr=0x%08lx GetRenderTargetData hr=0x%08lx%s%s\n",
             (unsigned long)ht, (unsigned long)htd, (unsigned long)hr, (unsigned long)hg, ok ? "" : " ",
             ok ? "" : why);
      test_hr(ok, "um_texture", FAILED(ht) ? ht : (FAILED(htd) ? htd : (FAILED(hr) ? hr : hg)));
   } else {
      test_skip("um_surface");
      test_skip("um_live");
      test_skip("um_lock");
      test_skip("um_texture");
   }

   if (dsurf)
      dsurf->lpVtbl->Release(dsurf);
   if (dtex)
      dtex->lpVtbl->Release(dtex);
   if (stex)
      stex->lpVtbl->Release(stex);
   if (rt)
      rt->lpVtbl->Release(rt);
   if (dst)
      dst->lpVtbl->Release(dst);
   if (src)
      src->lpVtbl->Release(src);
   dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -pointclip：点精灵加用户裁剪面，画进离屏渲染目标后读回，不出画面 ----------------------------------
 * 用法：d3d9probe -pointclip（板上走缺省路径；电脑上加 -warp，只验探针本身的逻辑）。
 *
 * 隐藏焦点窗口建 HAL 设备，256x256 A8R8G8B8 离屏渲染目标（CreateRenderTarget）设成 0 号渲染目标，固定功能
 * 画两个点（未变换顶点 XYZ|DIFFUSE、单位矩阵、光照关，阶段 0 取顶点色；POINTSIZE=32、POINTSPRITEENABLE=1）：
 *   A  NDC (0.5, 0)，像素 [176,208) 见方，绿；
 *   B  NDC (-0.5, 0)，像素 [48,80) 见方，蓝。
 * 点大于 1 像素，本驱动用点位置几何着色器把点展成四角，几何着色器把顶点的裁剪距离抄给四个角。两相：
 *   pc_noclip  CLIPPLANEENABLE=0：两点都画。读 A 中心 (192,128) 绿、B 中心 (64,128) 蓝、两点之间 (128,128)
 *              与外点 (128,40) 底色。
 *   pc_clip    CLIPPLANEENABLE=1、裁剪面 0 = (1,0,0,0)：单位变换下点积就是 NDC x，保留 x >= 0 的一侧。A 整个在
 *              保留侧照画，B 整个在裁掉的一侧：A 中心与 A 内离四角各 4 像素的四点 (180,116)、(203,116)、
 *              (180,139)、(203,139) 绿，B 中心与外点底色。
 * 两点都不跨裁剪面，按点的中心整点裁与按像素裁结果相同。B 在 pc_noclip 里画出、在 pc_clip 里不画，裁剪面
 * 不生效时 pc_clip 的 B 中心读回蓝。读点离点边至少 4 像素，像素中心约定差半个像素到不了这些点。
 * 判据：pc_window（隐藏焦点窗口与设备建成）、pc_create（渲染目标建成并设好、状态设好）、pc_noclip、pc_clip。 */
#define PC_SIZE 256u
#define PC_POINT_SIZE 32.0f
#define PC_GREEN 0x0000FF00ul
#define PC_BLUE 0x000000FFul

typedef struct {
   float x, y, z;
   DWORD color;
} pc_vertex;

static const pc_vertex g_pc_points[2] = {
   { 0.5f, 0.0f, 0.5f, 0xFF00FF00ul },  /* A：绿，保留侧 */
   { -0.5f, 0.0f, 0.5f, 0xFF0000FFul }, /* B：蓝，裁掉的一侧 */
};

static const st_pt g_pc_noclip_pts[4] = { { 192, 128, PC_GREEN }, /* A 中心 */
                                          { 64, 128, PC_BLUE },   /* B 中心 */
                                          { 128, 128, TRI_BG },   /* 两点之间 */
                                          { 128, 40, TRI_BG } };  /* 外点 */
static const st_pt g_pc_clip_pts[7] = { { 192, 128, PC_GREEN }, /* A 中心 */
                                        { 180, 116, PC_GREEN }, /* A 内离四角各 4 像素 */
                                        { 203, 116, PC_GREEN },
                                        { 180, 139, PC_GREEN },
                                        { 203, 139, PC_GREEN },
                                        { 64, 128, TRI_BG },    /* B 中心：裁掉 */
                                        { 128, 40, TRI_BG } };  /* 外点 */

/* 画一相并读回比对。clip 为 1 时开裁剪面 0。每步返回码与读到的值打在一行里。返回 1 = 画成且全部读点相符。 */
static int
pc_phase(IDirect3DDevice9Ex *dev, IDirect3DSurface9 *rt, int clip, const st_pt *pts, int npts, HRESULT *last)
{
   static const float plane[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
   const char *name = clip ? "pc_clip" : "pc_noclip";
   const char *step = "SetRenderState(CLIPPLANEENABLE)";
   unsigned long got[8];
   HRESULT hr, hrd = E_FAIL;
   int ok = 0, k;

   hr = dev->lpVtbl->SetRenderState(dev, D3DRS_CLIPPLANEENABLE, clip ? 1u : 0u);
   ST_TRY("SetClipPlane", dev->lpVtbl->SetClipPlane(dev, 0, plane));
   ST_TRY("Clear", dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(64, 64, 64), 1.0f, 0));
   ST_TRY("BeginScene", dev->lpVtbl->BeginScene(dev));
   ST_TRY("DrawPrimitiveUP", dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_POINTLIST, 2, g_pc_points, sizeof(pc_vertex)));
   ST_TRY("EndScene", dev->lpVtbl->EndScene(dev));
   if (SUCCEEDED(hr)) {
      step = "readback";
      ok = st_read_surface_points(dev, rt, pts, npts, got, &hrd);
      hr = hrd;
   }
   if (ok) {
      for (k = 0; k < npts; k++)
         if (got[k] != pts[k].want)
            ok = 0;
   }
   printf("  pointclip: %s draw/readback hr=0x%08lx (last step %s)", name, (unsigned long)hr, step);
   for (k = 0; k < npts; k++)
      printf(" (%d,%d)=0x%06lx want 0x%06lx", pts[k].x, pts[k].y, got[k], pts[k].want);
   printf("\n");
   *last = hr;
   return ok;
}

static void
run_pointclip(IDirect3D9Ex *d9)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   HWND w = NULL;
   IDirect3DDevice9Ex *dev = NULL;
   IDirect3DSurface9 *rt = NULL;
   D3DPRESENT_PARAMETERS pp;
   HRESULT hr = E_FAIL;
   const char *step = "CreateRenderTarget";
   float psize = PC_POINT_SIZE;
   DWORD psize_bits;

   memcpy(&psize_bits, &psize, sizeof(psize_bits));
   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("pc_window");
      test_skip("pc_create");
      test_skip("pc_noclip");
      test_skip("pc_clip");
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   if (n > 1)
      printf("  pointclip: %u adapters, running on adapter %u only\n", n, g_adapter);

   g_step = "pc_window";
   w = make_focus_window();
   if (!w)
      printf("ERROR: CreateWindowExA for the focus window failed gle=%lu\n", (unsigned long)GetLastError());
   memset(&pp, 0, sizeof(pp));
   pp.Windowed = TRUE;
   pp.SwapEffect = D3DSWAPEFFECT_COPY;
   pp.BackBufferCount = 1;
   pp.BackBufferFormat = D3DFMT_UNKNOWN;
   pp.hDeviceWindow = w;
   hr = w ? d9->lpVtbl->CreateDeviceEx(d9, g_adapter, D3DDEVTYPE_HAL, w,
                                       D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL, &dev)
          : E_HANDLE;
   printf("  adapter[%u]: CreateDeviceEx(HAL, copy, hidden) hr=0x%08lx dev=%p\n", g_adapter, (unsigned long)hr,
          (void *)dev);
   test_hr(SUCCEEDED(hr) && dev, "pc_window", hr);
   if (!dev) {
      test_skip("pc_create");
      test_skip("pc_noclip");
      test_skip("pc_clip");
      if (w)
         DestroyWindow(w);
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 渲染目标与固定状态：SetRenderTarget 把视口复位成渲染目标的整幅 256x256 */
   g_step = "pc_create";
   hr = dev->lpVtbl->CreateRenderTarget(dev, PC_SIZE, PC_SIZE, D3DFMT_A8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &rt,
                                        NULL);
   ST_TRY("SetRenderTarget", dev->lpVtbl->SetRenderTarget(dev, 0, rt));
   ST_TRY("st_reset_states", st_reset_states(dev));
   ST_TRY("SetFVF", dev->lpVtbl->SetFVF(dev, D3DFVF_XYZ | D3DFVF_DIFFUSE));
   ST_TRY("SetTextureStageState(COLOROP)",
          dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1));
   ST_TRY("SetTextureStageState(COLORARG1)",
          dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_DIFFUSE));
   ST_TRY("SetTextureStageState(ALPHAOP)",
          dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1));
   ST_TRY("SetTextureStageState(ALPHAARG1)",
          dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_DIFFUSE));
   ST_TRY("SetRenderState(POINTSIZE)", dev->lpVtbl->SetRenderState(dev, D3DRS_POINTSIZE, psize_bits));
   ST_TRY("SetRenderState(POINTSCALEENABLE)", dev->lpVtbl->SetRenderState(dev, D3DRS_POINTSCALEENABLE, FALSE));
   ST_TRY("SetRenderState(POINTSPRITEENABLE)", dev->lpVtbl->SetRenderState(dev, D3DRS_POINTSPRITEENABLE, TRUE));
   ST_TRY("SetRenderState(ALPHATESTENABLE)", dev->lpVtbl->SetRenderState(dev, D3DRS_ALPHATESTENABLE, FALSE));
   printf("  pointclip: %ux%u A8R8G8B8 render target, fixed-function points size %.0f, sprite on: hr=0x%08lx"
          " (last step %s)\n",
          PC_SIZE, PC_SIZE, (double)PC_POINT_SIZE, (unsigned long)hr, step);
   test_hr(SUCCEEDED(hr) && rt, "pc_create", hr);

   if (SUCCEEDED(hr) && rt) {
      HRESULT last = E_FAIL;
      g_step = "pc_noclip";
      int ok = pc_phase(dev, rt, 0, g_pc_noclip_pts, 4, &last);
      test_hr(ok, "pc_noclip", last);
      g_step = "pc_clip";
      ok = pc_phase(dev, rt, 1, g_pc_clip_pts, 7, &last);
      test_hr(ok, "pc_clip", last);
   } else {
      test_skip("pc_noclip");
      test_skip("pc_clip");
   }

   if (rt)
      rt->lpVtbl->Release(rt);
   dev->lpVtbl->Release(dev);
   if (w)
      DestroyWindow(w);
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

/* ---- -reclaim：先建 DirectDraw 设备，再在 D3D9 设备上反复建放大块纹理（TrackMania 第二帧的最短几步） -------
 * 用法：d3d9probe -reclaim（板上走缺省路径；电脑上可加 -9on12 或 -warp，只验探针本身的逻辑）。
 *
 * 复现的路径：开发板上 x86 的 TrackMania 先建一个 DirectDraw 设备（UMD 收到的 OpenAdapter 的 Interface 为 7），
 * 再建 D3D9 设备；第一帧窗口呈现之后，第二帧建 1920x1080 的渲染目标纹理并清屏，再建 512x512 的托管纹理、锁写后
 * PreLoad。UMD 的 BO 缓存把放回的大块（不小于 1 MiB）BO 让出给系统，下次取出时收回。32 位运行时在收回返回 S_OK
 * 时交回未初始化的分页栅栏值；驱动若把它当成分页点，下一次提交前的 GPU 等待（本上下文栅栏与分页栅栏两个对象）
 * 就被运行时拒绝，之后 Present 一直回 D3DERR_DEVICELOST。本模式按这个顺序只做最短的几步：
 *   0. 动态加载 ddraw.dll：DirectDrawCreateEx(IID_IDirectDraw7)、GetCaps、GetAvailableVidMem，然后释放。只记录
 *      返回码，不判（ddraw.dll 不存在或建不出时照常往下走）；
 *   1. 普通 D3D9 对象（Direct3DCreate9；-9on12/-warp 时 Direct3DCreate9On12），256x256 窗口建设备，参数照游戏：
 *      A8R8G8B8 后备缓冲、自动 D24S8 深度模板、DISCARD 交换、D3DCREATE_MIXED_VERTEXPROCESSING；
 *   2. 第 0 帧：清成深灰并 Present（窗口模式的 blt 呈现）；
 *   3. 共 RC_CYCLES 轮，每轮：建 1920x1080 A8R8G8B8 渲染目标纹理，设成渲染目标（不带深度）后清成绿色，换回后备
 *      缓冲；建 512x512 A8R8G8B8 托管纹理，LockRect 填蓝色、UnlockRect、PreLoad；后备缓冲清成深灰，StretchRect
 *      把绿纹理左上角 64x64 拷到 (64,96)，再用固定功能画一个 64x64 的四边形采样蓝纹理，放在 (128,96)；
 *      GetRenderTargetData 读回绿方块中心、蓝方块中心与底色各一点；Present；释放两张纹理，事件查询等 GPU 做完。
 *      从第二次循环起，两张纹理的 BO 由缓存取出，走收回。
 * 判据：rc_runtime、rc_window、rc_create、rc_frame0（第 0 帧 Present 为 D3D_OK）、rc_objects（每轮两张纹理都建成，
 * 设渲染目标、清屏、锁写、StretchRect 与绘制都成功）、rc_read（每轮三点读回都对）、rc_present（每轮 Present
 * 都是 D3D_OK）。另打一行 rc_umdlog:（记录，不判）：本进程 UMD 日志里 Interface=7 的 OpenAdapter 行数、诊断
 * 包装跳过行数与 device removed 行数；电脑上没有本项目的 UMD，打 not found。
 *
 * 画面（防闪烁规则见 docs/testing/display-safety.md）：256x256 窗口，类背景刷与清屏色都是深灰 (64,64,64)。第 0 帧只有深灰；
 * 此后每一帧都相同：深灰底上左边一个 64x64 绿方块 (0,200,0)、右边一个 64x64 蓝方块 (0,0,200)，帧与帧之间
 * 不变，最后一帧保持约 1.1 秒。全程只有一次变化（两个方块出现），没有闪烁、没有整屏换色。1920x1080 纹理在离屏
 * 渲染目标里，不上屏。 */
#define RC_CYCLES 6u
#define RC_RT_W 1920u
#define RC_RT_H 1080u
#define RC_MT_W 512u           /* 512x512x4 = 1 MiB，正好达到 BO 缓存的缺省让出阈值 */
#define RC_WIN 256u
#define RC_SQ 64               /* 两个方块的边长 */
#define RC_SQ_Y 96             /* 两个方块的上沿 */
#define RC_GREEN_X 64          /* 绿方块（StretchRect）的左沿 */
#define RC_BLUE_X 128          /* 蓝方块（采样）的左沿 */
#define RC_GREEN 0x0000C800ul  /* 读回期望值按 0x00RRGGBB 拼：(0,200,0) */
#define RC_BLUE 0x000000C8ul   /* (0,0,200) */
#define RC_TOL 2               /* 读回容差：清屏、无过滤拷贝与点采样都应精确，留 2 级余量 */
#define RC_FRAME_MS 250u       /* 两轮之间的间隔 */
#define RC_QUERY_MS 2000u      /* 每轮事件查询等完成的上限 */

typedef HRESULT(WINAPI *rc_ddraw_create_ex_fn)(GUID *, LPVOID *, REFIID, IUnknown *);

/* 第 0 步：先在本进程建一个 DirectDraw 设备，让 UMD 先收到 Interface 为 7 的 OpenAdapter 与 CreateDevice
   （TrackMania 的顺序）。只记录返回码；ddraw.dll 留在进程里不卸载，游戏也不卸。 */
static void
rc_ddraw_first(void)
{
   HMODULE m;
   rc_ddraw_create_ex_fn create_ex;
   IDirectDraw7 *dd = NULL;
   DDCAPS hal, hel;
   DDSCAPS2 vcaps;
   DWORD total = 0, avail = 0;
   HRESULT hr, hc = E_FAIL, hv = E_FAIL;

   g_step = "rc_ddraw";
   m = LoadLibraryA("ddraw.dll");
   if (!m) {
      printf("  reclaim: ddraw.dll not loaded gle=%lu; the DirectDraw device step is skipped\n",
             (unsigned long)GetLastError());
      return;
   }
   create_ex = (rc_ddraw_create_ex_fn)(void *)(uintptr_t)GetProcAddress(m, "DirectDrawCreateEx");
   if (!create_ex) {
      printf("  reclaim: ddraw.dll has no DirectDrawCreateEx gle=%lu; the DirectDraw device step is skipped\n",
             (unsigned long)GetLastError());
      return;
   }
   hr = create_ex(NULL, (LPVOID *)&dd, &IID_IDirectDraw7, NULL);
   if (SUCCEEDED(hr) && dd) {
      memset(&hal, 0, sizeof(hal));
      memset(&hel, 0, sizeof(hel));
      hal.dwSize = sizeof(hal);
      hel.dwSize = sizeof(hel);
      hc = dd->lpVtbl->GetCaps(dd, &hal, &hel);
      memset(&vcaps, 0, sizeof(vcaps));
      vcaps.dwCaps = DDSCAPS_VIDEOMEMORY | DDSCAPS_LOCALVIDMEM;
      hv = dd->lpVtbl->GetAvailableVidMem(dd, &vcaps, &total, &avail);
   }
   printf("  reclaim: ddraw DirectDrawCreateEx(IDirectDraw7) hr=0x%08lx GetCaps hr=0x%08lx hal_caps=0x%08lx "
          "GetAvailableVidMem hr=0x%08lx total=%lu free=%lu\n",
          (unsigned long)hr, (unsigned long)hc, (unsigned long)hal.dwCaps, (unsigned long)hv, (unsigned long)total,
          (unsigned long)avail);
   if (dd)
      dd->lpVtbl->Release(dd);
}

/* 后备缓冲读回三点（绿方块中心、蓝方块中心、左上底色），按 0x00RRGGBB 拼；返回读回调用的返回码 */
static HRESULT
rc_read_points(IDirect3DDevice9 *dev, IDirect3DSurface9 *bb, IDirect3DSurface9 *mem, unsigned long px[3])
{
   static const int pts[3][2] = {
      { RC_GREEN_X + RC_SQ / 2, RC_SQ_Y + RC_SQ / 2 },
      { RC_BLUE_X + RC_SQ / 2, RC_SQ_Y + RC_SQ / 2 },
      { TRI_OUT_X, TRI_OUT_Y },
   };
   D3DLOCKED_RECT lr;
   HRESULT hr = dev->lpVtbl->GetRenderTargetData(dev, bb, mem);
   px[0] = px[1] = px[2] = 0xFFFFFFFFul;
   if (FAILED(hr))
      return hr;
   hr = mem->lpVtbl->LockRect(mem, &lr, NULL, D3DLOCK_READONLY);
   if (FAILED(hr))
      return hr;
   for (int i = 0; i < 3; i++) {
      /* A8R8G8B8 小端内存字节序是 B,G,R,A；Alpha 不查 */
      const unsigned char *p = (const unsigned char *)lr.pBits + (size_t)pts[i][1] * (size_t)lr.Pitch +
                               (size_t)pts[i][0] * 4u;
      px[i] = (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16);
   }
   mem->lpVtbl->UnlockRect(mem);
   return S_OK;
}

static int
rc_near(unsigned long got, unsigned long want)
{
   for (int s = 0; s < 24; s += 8) {
      const int g = (int)((got >> s) & 0xFFu), w = (int)((want >> s) & 0xFFu);
      if (abs(g - w) > RC_TOL)
         return 0;
   }
   return 1;
}

static void
rc_skip_rest(void)
{
   test_skip("rc_frame0");
   test_skip("rc_objects");
   test_skip("rc_read");
   test_skip("rc_present");
}

/* 第 3 步的一轮。返回值写进 *objects_ok / *read_ok，Present 的返回码写进 *present_hr；整轮一行日志。 */
static void
rc_cycle(IDirect3DDevice9 *dev, IDirect3DSurface9 *bb, IDirect3DSurface9 *ds, IDirect3DSurface9 *mem,
         IDirect3DQuery9 *q, unsigned cycle, int *objects_ok, int *read_ok, HRESULT *present_hr)
{
   IDirect3DTexture9 *rt = NULL, *mt = NULL;
   IDirect3DSurface9 *rts = NULL;
   D3DLOCKED_RECT lr;
   unsigned long px[3];
   const float x0 = (float)RC_BLUE_X - 0.5f, y0 = (float)RC_SQ_Y - 0.5f;
   const float x1 = x0 + (float)RC_SQ, y1 = y0 + (float)RC_SQ;
   /* XYZRHW + TEX1：像素中心按 D3D9 的约定减 0.5，四边形恰好盖住 64x64 个像素 */
   const float quad[4][6] = {
      { x0, y0, 0.0f, 1.0f, 0.0f, 0.0f },
      { x1, y0, 0.0f, 1.0f, 1.0f, 0.0f },
      { x0, y1, 0.0f, 1.0f, 0.0f, 1.0f },
      { x1, y1, 0.0f, 1.0f, 1.0f, 1.0f },
   };
   RECT src = { 0, 0, RC_SQ, RC_SQ };
   RECT dst = { RC_GREEN_X, RC_SQ_Y, RC_GREEN_X + RC_SQ, RC_SQ_Y + RC_SQ };
   HRESULT hr1, hr2, hr3, hr4, hm1, hm2, hm3, hf1, hf2, hf3, hf4, hf5, hrd, hp, hq = S_OK, hcoop;
   DWORD qt0;

   /* 渲染目标纹理：建、取 0 级表面、设成渲染目标（不带深度）、清绿，再换回后备缓冲与自动深度模板 */
   hr1 = dev->lpVtbl->CreateTexture(dev, RC_RT_W, RC_RT_H, 1, D3DUSAGE_RENDERTARGET, D3DFMT_A8R8G8B8, D3DPOOL_DEFAULT,
                                    &rt, NULL);
   hr2 = SUCCEEDED(hr1) ? rt->lpVtbl->GetSurfaceLevel(rt, 0, &rts) : hr1;
   hr3 = SUCCEEDED(hr2) ? dev->lpVtbl->SetRenderTarget(dev, 0, rts) : hr2;
   if (SUCCEEDED(hr3))
      dev->lpVtbl->SetDepthStencilSurface(dev, NULL);
   hr4 = SUCCEEDED(hr3) ? dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET, D3DCOLOR_XRGB(0, 200, 0), 1.0f, 0) : hr3;
   dev->lpVtbl->SetRenderTarget(dev, 0, bb);
   dev->lpVtbl->SetDepthStencilSurface(dev, ds);

   /* 托管纹理：建、锁 0 级填蓝、解锁、PreLoad（运行时把系统内存副本传进显存副本） */
   hm1 = dev->lpVtbl->CreateTexture(dev, RC_MT_W, RC_MT_W, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &mt, NULL);
   hm2 = SUCCEEDED(hm1) ? mt->lpVtbl->LockRect(mt, 0, &lr, NULL, 0) : hm1;
   hm3 = hm2;
   if (SUCCEEDED(hm2)) {
      for (unsigned y = 0; y < RC_MT_W; y++) {
         unsigned char *row = (unsigned char *)lr.pBits + (size_t)y * (size_t)lr.Pitch;
         for (unsigned x = 0; x < RC_MT_W; x++) {
            row[x * 4 + 0] = 200;   /* B */
            row[x * 4 + 1] = 0;     /* G */
            row[x * 4 + 2] = 0;     /* R */
            row[x * 4 + 3] = 0xFF;  /* A */
         }
      }
      hm3 = mt->lpVtbl->UnlockRect(mt, 0);
   }
   if (SUCCEEDED(hm3))
      mt->lpVtbl->PreLoad(mt);

   /* 这一帧：清深灰，拷绿方块，画蓝方块 */
   hf1 = dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL,
                            D3DCOLOR_XRGB(64, 64, 64), 1.0f, 0);
   hf2 = rts ? dev->lpVtbl->StretchRect(dev, rts, &src, bb, &dst, D3DTEXF_NONE) : E_FAIL;
   hf3 = dev->lpVtbl->BeginScene(dev);
   hf4 = E_FAIL;
   if (SUCCEEDED(hf3) && SUCCEEDED(hm3)) {
      dev->lpVtbl->SetTexture(dev, 0, (IDirect3DBaseTexture9 *)mt);
      hf4 = dev->lpVtbl->DrawPrimitiveUP(dev, D3DPT_TRIANGLESTRIP, 2, quad, 6 * sizeof(float));
      dev->lpVtbl->SetTexture(dev, 0, NULL);
   }
   hf5 = SUCCEEDED(hf3) ? dev->lpVtbl->EndScene(dev) : hf3;
   hrd = rc_read_points(dev, bb, mem, px);
   hp = dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL);
   hcoop = dev->lpVtbl->TestCooperativeLevel(dev);

   if (rts)
      rts->lpVtbl->Release(rts);
   if (rt)
      rt->lpVtbl->Release(rt);
   if (mt)
      mt->lpVtbl->Release(mt);

   /* 等 GPU 做完这一轮，下一轮取出的 BO 不再忙，BO 缓存才会把它交出来（收回走在取出路径上） */
   qt0 = GetTickCount();
   if (q) {
      hq = q->lpVtbl->Issue(q, D3DISSUE_END);
      if (SUCCEEDED(hq)) {
         do {
            hq = q->lpVtbl->GetData(q, NULL, 0, D3DGETDATA_FLUSH);
         } while (hq == S_FALSE && GetTickCount() - qt0 < RC_QUERY_MS);
      }
   }

   *objects_ok = SUCCEEDED(hr4) && SUCCEEDED(hm3) && SUCCEEDED(hf1) && SUCCEEDED(hf2) && SUCCEEDED(hf4) &&
                 SUCCEEDED(hf5);
   *read_ok = SUCCEEDED(hrd) && rc_near(px[0], RC_GREEN) && rc_near(px[1], RC_BLUE) && rc_near(px[2], TRI_BG);
   *present_hr = hp;
   printf("  reclaim: cycle %u rt create/level/set/clear=0x%08lx/0x%08lx/0x%08lx/0x%08lx managed "
          "create/lock/unlock=0x%08lx/0x%08lx/0x%08lx frame clear/stretch/begin/draw/end=0x%08lx/0x%08lx/0x%08lx/"
          "0x%08lx/0x%08lx readback hr=0x%08lx green=0x%06lx blue=0x%06lx bg=0x%06lx Present=0x%08lx "
          "TestCooperativeLevel=0x%08lx query=0x%08lx after %lu ms\n",
          cycle, (unsigned long)hr1, (unsigned long)hr2, (unsigned long)hr3, (unsigned long)hr4, (unsigned long)hm1,
          (unsigned long)hm2, (unsigned long)hm3, (unsigned long)hf1, (unsigned long)hf2, (unsigned long)hf3,
          (unsigned long)hf4, (unsigned long)hf5, (unsigned long)hrd, px[0], px[1], px[2], (unsigned long)hp,
          (unsigned long)hcoop, (unsigned long)hq, (unsigned long)(GetTickCount() - qt0));
}

/* 本进程 UMD 日志（路径同 report_umd_ff_log）里与本模式有关的三类行，只记录。interface7 是 DirectDraw 设备
   在本驱动上打开的次数；wrap_skipped 为 1 说明 D3D9 设备的运行时回调诊断包装因先有别的运行时而没装；
   device_removed 是设备判移除的行数，修好之后应为 0。 */
static void
report_umd_reclaim_log(void)
{
   char path[MAX_PATH];
   char self[MAX_PATH];
   char line[1024];
   FILE *f;
   int if7 = 0, skipped = 0, removed = 0, screens = 0, mine = 0, segments = 0;
   snprintf(path, sizeof(path), "C:\\rock5t\\tmp\\d3d10umd-%lu.log", (unsigned long)GetCurrentProcessId());
   if (!GetModuleFileNameA(NULL, self, sizeof(self)))
      self[0] = 0;
   f = fopen(path, "rb");
   if (!f) {
      printf("rc_umdlog: %s not found (no rk3588 UMD file log in this process)\n", path);
      return;
   }
   while (fgets(line, sizeof(line), f)) {
      /* 同 pid 复用时文件里有更早进程的段落：遇到段头从零数，且只数段头写着本程序路径的那一段 */
      if (strncmp(line, "=== d3d10umd X1 log, pid", 24) == 0) {
         if7 = skipped = removed = screens = 0;
         mine = self[0] && strstr(line, self) != NULL;
         segments += mine;
         continue;
      }
      if (!mine)
         continue;
      if (strstr(line, "OpenAdapter: ACCEPT Interface=7 "))
         if7++;
      if (strstr(line, "runtime callback probe skipped"))
         skipped++;
      if (strstr(line, "device removed owner=d3d9-lost"))
         removed++;
      if (strstr(line, "panfrost screen ok"))
         screens++;
   }
   fclose(f);
   if (!segments) {
      printf("rc_umdlog: %s has no segment of this program (left by an earlier process with the same pid)\n",
             path);
      return;
   }
   printf("rc_umdlog: %s interface7=%d wrap_skipped=%d device_removed=%d umd_devices=%d\n", path, if7, skipped, removed,
          screens);
}

static void
run_reclaim(ID3D12Device *d12)
{
   IDirect3D9 *d9 = NULL;
   IDirect3DDevice9 *dev = NULL;
   IDirect3DSurface9 *bb = NULL, *ds = NULL, *mem = NULL;
   IDirect3DQuery9 *q = NULL;
   D3DPRESENT_PARAMETERS pp;
   HWND w = NULL;
   HRESULT hr;
   UINT n = 0;
   int objects_all = 1, read_all = 1, present_all = 1;

   rc_ddraw_first();

   g_step = "rc_runtime";
   if (g_9on12) {
      D3D9ON12_ARGS args;
      memset(&args, 0, sizeof(args));
      args.Enable9On12 = TRUE;
      args.pD3D12Device = (IUnknown *)d12;
      d9 = d12 ? Direct3DCreate9On12(D3D_SDK_VERSION, &args, 1) : NULL;
   } else {
      d9 = Direct3DCreate9(D3D_SDK_VERSION);
   }
   printf("  reclaim: %s d9=%p\n", g_9on12 ? "Direct3DCreate9On12" : "Direct3DCreate9", (void *)d9);
   test_result(d9 != NULL, "rc_runtime");
   if (!d9) {
      test_skip("rc_window");
      test_skip("rc_create");
      rc_skip_rest();
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }
   n = d9->lpVtbl->GetAdapterCount(d9);

   g_step = "rc_window";
   w = make_probe_window("gpu-win d3d9probe reclaim window", "d3d9probe -reclaim");
   if (!w)
      printf("ERROR: CreateWindowExA for the reclaim window failed gle=%lu\n", (unsigned long)GetLastError());
   test_result(w != NULL, "rc_window");
   if (!w) {
      test_skip("rc_create");
      rc_skip_rest();
      d9->lpVtbl->Release(d9);
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   g_step = "rc_create";
   memset(&pp, 0, sizeof(pp));
   pp.BackBufferWidth = RC_WIN;
   pp.BackBufferHeight = RC_WIN;
   pp.BackBufferFormat = D3DFMT_A8R8G8B8;
   pp.BackBufferCount = 1;
   pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
   pp.hDeviceWindow = w;
   pp.Windowed = TRUE;
   pp.EnableAutoDepthStencil = TRUE;
   pp.AutoDepthStencilFormat = D3DFMT_D24S8;
   pp.PresentationInterval = D3DPRESENT_INTERVAL_DEFAULT;
   hr = d9->lpVtbl->CreateDevice(d9, g_adapter, D3DDEVTYPE_HAL, w, D3DCREATE_MIXED_VERTEXPROCESSING, &pp, &dev);
   printf("  reclaim: CreateDevice(HAL, adapter %u, windowed %ux%u A8R8G8B8 + D24S8, MIXED) hr=0x%08lx dev=%p\n",
          g_adapter, RC_WIN, RC_WIN, (unsigned long)hr, (void *)dev);
   test_hr(SUCCEEDED(hr) && dev, "rc_create", hr);
   if (!dev) {
      rc_skip_rest();
      DestroyWindow(w);
      d9->lpVtbl->Release(d9);
      list_modules();
      result(EXIT_FAIL, n);
      return;
   }

   /* 后备缓冲、自动深度模板、读回用的系统内存表面、等 GPU 用的事件查询；固定功能的采样状态一次设好 */
   hr = dev->lpVtbl->GetBackBuffer(dev, 0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->GetDepthStencilSurface(dev, &ds);
   if (SUCCEEDED(hr))
      hr = dev->lpVtbl->CreateOffscreenPlainSurface(dev, RC_WIN, RC_WIN, D3DFMT_A8R8G8B8, D3DPOOL_SYSTEMMEM, &mem, NULL);
   if (SUCCEEDED(hr) && FAILED(dev->lpVtbl->CreateQuery(dev, D3DQUERYTYPE_EVENT, &q)))
      q = NULL;
   if (FAILED(hr))
      printf("ERROR: -reclaim: back buffer / depth-stencil / SYSTEMMEM surface hr=0x%08lx\n", (unsigned long)hr);
   dev->lpVtbl->SetRenderState(dev, D3DRS_LIGHTING, FALSE);
   dev->lpVtbl->SetRenderState(dev, D3DRS_ZENABLE, D3DZB_FALSE);
   dev->lpVtbl->SetRenderState(dev, D3DRS_CULLMODE, D3DCULL_NONE);
   dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLOROP, D3DTOP_SELECTARG1);
   dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
   dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG1);
   dev->lpVtbl->SetTextureStageState(dev, 0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
   dev->lpVtbl->SetTextureStageState(dev, 1, D3DTSS_COLOROP, D3DTOP_DISABLE);
   dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MINFILTER, D3DTEXF_POINT);
   dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MAGFILTER, D3DTEXF_POINT);
   dev->lpVtbl->SetSamplerState(dev, 0, D3DSAMP_MIPFILTER, D3DTEXF_NONE);
   dev->lpVtbl->SetFVF(dev, D3DFVF_XYZRHW | D3DFVF_TEX1);

   /* 第 0 帧：只有深灰，窗口模式的 blt 呈现 */
   g_step = "rc_frame0";
   if (SUCCEEDED(hr)) {
      HRESULT hc = dev->lpVtbl->Clear(dev, 0, NULL, D3DCLEAR_TARGET | D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL,
                                      D3DCOLOR_XRGB(64, 64, 64), 1.0f, 0);
      HRESULT hp = SUCCEEDED(hc) ? dev->lpVtbl->Present(dev, NULL, NULL, NULL, NULL) : hc;
      printf("  reclaim: frame 0 Clear/Present hr=0x%08lx/0x%08lx\n", (unsigned long)hc, (unsigned long)hp);
      test_hr(hp == D3D_OK, "rc_frame0", hp);
      pump_for_ms(RC_FRAME_MS);

      g_step = "rc_cycles";
      for (unsigned i = 1; i <= RC_CYCLES; i++) {
         int objects_ok = 0, read_ok = 0;
         HRESULT present_hr = E_FAIL;
         rc_cycle(dev, bb, ds, mem, q, i, &objects_ok, &read_ok, &present_hr);
         objects_all &= objects_ok;
         read_all &= read_ok;
         present_all &= present_hr == D3D_OK;
         pump_for_ms(i == RC_CYCLES ? TRI_HOLD_MS : RC_FRAME_MS);
      }
      test_result(objects_all, "rc_objects");
      test_result(read_all, "rc_read");
      test_result(present_all, "rc_present");
   } else {
      rc_skip_rest();
   }

   g_step = "rc_exit";
   if (q)
      q->lpVtbl->Release(q);
   if (mem)
      mem->lpVtbl->Release(mem);
   if (ds)
      ds->lpVtbl->Release(ds);
   if (bb)
      bb->lpVtbl->Release(bb);
   dev->lpVtbl->Release(dev);
   DestroyWindow(w);
   d9->lpVtbl->Release(d9);
   report_umd_reclaim_log();
   list_modules();
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

static void
check_adapters(IDirect3D9Ex *d9, HWND focus)
{
   UINT n = d9->lpVtbl->GetAdapterCount(d9);
   int ident_ok = 1, caps_ok = 1, create_ok = 1;

   g_step = "adapter_enum";
   test_result(n >= 1, "adapter_enum");
   if (n == 0) {
      test_skip("adapter_ident");
      test_skip("caps_hal");
      test_skip("create_hal");
      list_modules();
      result(EXIT_FAIL, 0);
      return;
   }

   for (UINT i = 0; i < n; i++) {
      D3DADAPTER_IDENTIFIER9 id;
      HRESULT hr;
      memset(&id, 0, sizeof(id));
      g_step = "adapter_ident";
      hr = d9->lpVtbl->GetAdapterIdentifier(d9, i, 0, &id);
      printf("  adapter[%u]: GetAdapterIdentifier hr=0x%08lx driver=\"%s\" desc=\"%s\" vendor=0x%04lx device=0x%04lx\n",
             i, (unsigned long)hr, SUCCEEDED(hr) ? id.Driver : "?", SUCCEEDED(hr) ? id.Description : "?",
             (unsigned long)id.VendorId, (unsigned long)id.DeviceId);
      if (FAILED(hr))
         ident_ok = 0;

      /* 顺序：GetDeviceCaps(HAL) 也会打开适配器（装 UMD），它先失败时 CreateDeviceEx 不必再试 */
      D3DCAPS9 caps;
      memset(&caps, 0, sizeof(caps));
      g_step = "caps_hal";
      hr = d9->lpVtbl->GetDeviceCaps(d9, i, D3DDEVTYPE_HAL, &caps);
      printf("  adapter[%u]: GetDeviceCaps(HAL)  hr=0x%08lx", i, (unsigned long)hr);
      if (SUCCEEDED(hr))
         printf(" vs=0x%08lx ps=0x%08lx", (unsigned long)caps.VertexShaderVersion,
                (unsigned long)caps.PixelShaderVersion);
      printf("\n");
      if (FAILED(hr))
         caps_ok = 0;

      g_step = "create_hal";
      IDirect3DDevice9Ex *dev = NULL;
      D3DPRESENT_PARAMETERS pp;
      memset(&pp, 0, sizeof(pp));
      pp.Windowed = TRUE;
      pp.SwapEffect = D3DSWAPEFFECT_DISCARD;
      pp.hDeviceWindow = focus;
      pp.BackBufferFormat = D3DFMT_UNKNOWN;
      /* 只记录返回码：SUCCEEDED 时立刻释放，证明销毁路径也不出问题；不画任何东西 */
      hr = d9->lpVtbl->CreateDeviceEx(d9, i, D3DDEVTYPE_HAL, focus,
                                      D3DCREATE_HARDWARE_VERTEXPROCESSING | D3DCREATE_FPU_PRESERVE, &pp, NULL,
                                      &dev);
      printf("  adapter[%u]: CreateDeviceEx(HAL) hr=0x%08lx dev=%p\n", i, (unsigned long)hr, (void *)dev);
      if (SUCCEEDED(hr) && dev)
         dev->lpVtbl->Release(dev);
      if (FAILED(hr))
         create_ok = 0;
   }

   test_result(ident_ok, "adapter_ident");
   test_result(caps_ok, "caps_hal");
   test_result(create_ok, "create_hal");
   list_modules();
   /* RESULT 行的 exit 与进程退出码同源（都看 g_fail）：caps_hal 等单项 FAIL 而 create_hal 过时两者一致 */
   result(g_fail ? EXIT_FAIL : EXIT_PASS, n);
}

int
main(int argc, char **argv)
{
   IDirect3D9Ex *d9 = NULL;
   ID3D12Device *d12 = NULL;
   HWND focus = NULL;
   int have_d9 = 0;
   int code = EXIT_FAIL;

   for (int i = 1; i < argc; i++) {
      const char *a = argv[i];
      if (strcmp(a, "-9on12") == 0) {
         g_9on12 = 1;
      } else if (strcmp(a, "-warp") == 0) {
         g_warp = 1;
      } else if (strcmp(a, "-clear") == 0) {
         g_clear = 1;
      } else if (strcmp(a, "-tri") == 0) {
         g_tri = 1;
      } else if (strcmp(a, "-ff") == 0) {
         g_ff = 1;
      } else if (strcmp(a, "-ff2") == 0) {
         g_ff2 = 1;
      } else if (strcmp(a, "-states") == 0) {
         g_states = 1;
      } else if (strcmp(a, "-tex") == 0) {
         g_tex = 1;
      } else if (strcmp(a, "-const") == 0) {
         g_const = 1;
      } else if (strcmp(a, "-query") == 0) {
         g_query = 1;
      } else if (strcmp(a, "-share") == 0) {
         g_share = 1;
      } else if (strcmp(a, "-mpo") == 0) {
         g_mpo = 1;
      } else if (strcmp(a, "-ropt") == 0) {
         g_ropt = 1;
      } else if (strcmp(a, "-fs") == 0) {
         g_fs = 1;
      } else if (strcmp(a, "-fsreset") == 0) {
         g_fsreset = 1;
      } else if (strcmp(a, "-fsgame") == 0) {
         /* -fsgame 是 -fsreset 的变体：互斥检查、看门狗时限与入口都沿用 -fsreset 的 */
         g_fsreset = 1;
         g_fsgame = 1;
      } else if (strcmp(a, "-fsblack") == 0) {
         /* -fsblack 用 -fsgame 的建设备参数与 -fsreset 的入口，循环换成逐帧判黑帧 */
         g_fsreset = 1;
         g_fsgame = 1;
         g_fsblack = 1;
      } else if (strcmp(a, "-removed") == 0) {
         g_removed = 1;
      } else if (strcmp(a, "-usermem") == 0) {
         g_usermem = 1;
      } else if (strcmp(a, "-pointclip") == 0) {
         g_pointclip = 1;
      } else if (strcmp(a, "-reclaim") == 0) {
         g_reclaim = 1;
      } else if (strcmp(a, "-rmwait") == 0 && i + 1 < argc) {
         const unsigned long v = strtoul(argv[++i], NULL, 10);
         if (v < 5000ul || v > 600000ul) {
            printf("ERROR: -rmwait takes a wait window in ms (5000..600000), got \"%s\"\n", argv[i]);
            return EXIT_USAGE;
         }
         g_rmwait_ms = (uint32_t)v;
      } else if (strcmp(a, "-sharechild") == 0 && i + 1 < argc) {
         /* 内部参数：-share 的父进程起子进程时带上共享句柄（旧式全局句柄，按值传） */
         g_sharechild_handle = strtoull(argv[++i], NULL, 16);
         if (g_sharechild_handle == 0) {
            printf("ERROR: -sharechild takes a non-zero shared handle, got \"%s\"\n", argv[i]);
            return EXIT_USAGE;
         }
      } else if (strcmp(a, "-wpftier") == 0) {
         g_wpftier = 1;
      } else if (strcmp(a, "-t") == 0 && i + 1 < argc) {
         const unsigned long v = strtoul(argv[++i], NULL, 10);
         if (v == 0 || v > 24 * 3600 * 1000ul) {
            printf("ERROR: -t takes a timeout in ms (1..86400000), got \"%s\"\n", argv[i]);
            return EXIT_USAGE;
         }
         g_timeout_ms = (uint32_t)v;
         g_timeout_given = 1;
      } else if (strcmp(a, "-h") == 0) {
         printf("d3d9probe %s\n"
                "usage: d3d9probe [-clear] [-tri] [-ff] [-ff2] [-states] [-tex] [-const] [-query] [-share]\n"
                "                 [-mpo] [-ropt] [-fs] [-fsreset] [-fsgame] [-fsblack] [-removed] [-usermem] [-pointclip]\n"
                "                 [-reclaim] [-9on12]\n"
                "                 [-warp]\n"
                "                 [-wpftier]\n"
                "                 [-t <timeout ms>] [-rmwait <ms>] [-h]\n"
                "  default  Direct3DCreate9Ex; per adapter: GetAdapterIdentifier, GetDeviceCaps(HAL),\n"
                "           CreateDeviceEx(HAL) return codes; lists rk3588gpu_umd*/d3d10warp/d3d9on12 modules\n"
                "  adapter  every mode prints \"d3d9: using adapter[N]\": the adapter whose driver is\n"
                "           rk3588gpu_umd*, else the first one whose vendor is not 0x1414 (Microsoft\n"
                "           software adapters), else adapter 0; -9on12/-warp always use adapter 0\n"
                "  -9on12   get IDirect3D9Ex via Direct3DCreate9On12Ex on a D3D12 device (default adapter)\n"
                "  -warp    same, but the D3D12 device is on the Microsoft Basic Render Driver\n"
                "           (EnumWarpAdapter); needs no GPU vendor driver - PC validation mode\n"
                "  -clear   visible 256x256 window (session 1), Clear red, Present, GetRenderTargetData\n"
                "           readback compare; holds the red window ~2 s; combinable with -9on12/-warp\n"
                "  -tri     visible 256x256 window (session 1) on a fixed dark-gray background; draws one\n"
                "           triangle per shader group (vs_1_1/ps_1_4 green, vs_2_0/ps_2_0 blue,\n"
                "           vs_3_0/ps_3_0 yellow, then a vs_3_0/ps_3_0 pair linked only through TANGENT1,\n"
                "           BINORMAL1, DEPTH1 and TEXCOORD8 varyings declared in a different register order on\n"
                "           each side: white only if all four pair up by usage and index; picture: green, blue,\n"
                "           yellow, white triangle on dark gray, one per ~1.1 s, no flashing), each held\n"
                "           ~1.1 s, readback compare inside/outside the\n"
                "           triangle; ~300 ms after each Present also reads the screen (DWM-composed\n"
                "           desktop DC) at the triangle center and a window corner (tri_scr_in/bg);\n"
                "           before the first Present it reads the window corner (tri_screen_pre, live=1\n"
                "           when it shows the dark-gray class brush, i.e. the desktop compositor runs);\n"
                "           topmost window at (64,64); mutually exclusive with -clear; combinable with\n"
                "           -9on12/-warp\n"
                "  -ff      visible 256x256 window (session 1) on a fixed dark-gray background; no shaders,\n"
                "           one fixed-function triangle per phase: base green, +directional light cyan,\n"
                "           +full fog blue, +two texture stages orange; each held ~1.1 s, readback compare\n"
                "           inside/outside; prints ff_umdlog: whether the UMD X1 log has $FF shader lines\n"
                "           and how many devices this process created on the rk3588 UMD (umd_devices);\n"
                "           mutually exclusive with -clear/-tri; combinable with -9on12/-warp\n"
                "  -ff2     visible 256x256 window (session 1) on a fixed dark-gray background; one static\n"
                "           frame per fixed-function phase, each held ~1.1 s, readback compare: directional\n"
                "           light, point light, spot light, three lights summed (white), specular,\n"
                "           vertex fog, table fog, texture coordinate transform (D3DTS_TEXTURE0 + COUNT2);\n"
                "           point-light phases draw a 64x64 point sprite; mutually exclusive with the\n"
                "           other visible modes; combinable with -9on12/-warp\n"
                "  -states  visible 256x256 window (session 1) on a fixed dark-gray background; one static\n"
                "           frame per state, each held ~1.1 s, readback compare: alpha test, user clip\n"
                "           plane, point sprite, sRGB write, cull (CULL_CW), wireframe/point fill, depth\n"
                "           bias, two-sided stencil, blend op + separate alpha, color write mask, MRT\n"
                "           (oC0/oC1), sampler border color, anisotropic filtering, mip LOD bias, sRGB\n"
                "           texture read, vertex texture, texture-coordinate wrap (WRAP0; two small\n"
                "           yellow/red triangles), ZENABLE=USEW (red triangle, SKIP without\n"
                "           D3DPRASTERCAPS_WBUFFER), dual-source blend (SRCCOLOR2; gray-green triangle,\n"
                "           SKIP without the caps bit, or under -9on12 when the D3D12 runtime rejects\n"
                "           the blend state that D3D9On12 builds), large depth bias (DEPTHBIAS=-1000,\n"
                "           green triangle over red, blue triangle on the right); both depth bias\n"
                "           phases SKIP without D3DPRASTERCAPS_DEPTHBIAS; mutually\n"
                "           exclusive with -clear/-tri/-ff/-ff2/-tex/-const;\n"
                "           combinable with -9on12/-warp\n"
                "  -tex     visible 256x256 window (session 1) on a fixed dark-gray background; no shaders,\n"
                "           one static frame per phase: DXT1 red / DXT3 green / DXT5 blue sampled triangles,\n"
                "           render-to-texture (green rect on blue, sampled back), cube texture (red, +Z\n"
                "           face), volume texture (magenta), StretchRect (yellow rect); each held ~1.1 s,\n"
                "           readback compare; mutually exclusive with -clear/-tri/-ff/-ff2/-states/-const;\n"
                "           combinable with -9on12/-warp\n"
                "  -const   visible 256x256 window (session 1) on a fixed dark-gray background; one static\n"
                "           frame per phase, each held ~1.1 s, readback compare: vs_3_0 rep loop on integer\n"
                "           constant i0, ps_3_0 if b0 boolean branch, stream-frequency instancing\n"
                "           (SetStreamSourceFreq + DrawIndexedPrimitive, 2 instances), user-memory vertices\n"
                "           (DrawPrimitiveUP), two streams (position + color), indexed user-memory\n"
                "           vertices (DrawIndexedPrimitiveUP); mutually exclusive with the other\n"
                "           visible modes; combinable with -9on12/-warp\n"
                "  -query   visible 256x256 window (session 1), one static frame on a dark-gray background\n"
                "           (green triangle, held ~1.1 s); six queries on that frame: EVENT completion,\n"
                "           occlusion count of the known triangle (5824 px, tolerance 5%%), occlusion of a\n"
                "           fully off-screen triangle (must be 0), two TIMESTAMPs whose values must\n"
                "           increase, and TIMESTAMPFREQ (plausible tick rate; an unwritten output is\n"
                "           SKIP only under -9on12/-warp); readback of the triangle inside/outside;\n"
                "           mutually exclusive with the other modes; combinable with -9on12/-warp\n"
                "  -share   no visible window (hidden focus window); D3D9Ex creates a 64x64 A8R8G8B8\n"
                "           RENDERTARGET shared texture filled with four colored quadrants, self readback,\n"
                "           a child process opens the shared handle and compares pixel by pixel, D3D11\n"
                "           opens the D3D9Ex texture and reads it back, and D3D9Ex opens a D3D11\n"
                "           MISC_SHARED RENDER_TARGET|SHADER_RESOURCE texture and reads it back; a\n"
                "           RENDER_TARGET-only D3D11 texture is also opened by D3D9Ex: counted into\n"
                "           pass/fail as sh_rt_only when the D3D11 device reports DisplayableTexture=1\n"
                "           (and not under -9on12/-warp), otherwise printed as one \"share: record\"\n"
                "           line only; the D3D11 device goes on the DXGI\n"
                "           adapter with the D3D9 adapter's vendor/device id (else its description),\n"
                "           the two D3D11 items are SKIP when there is none, and SKIP under\n"
                "           -9on12/-warp when the handle is rejected with 0x80070057 (D3D9On12 shared\n"
                "           handles are not D3DKMT handles). Five FP16/sRGB items follow: a 64x64\n"
                "           R16G16B16A16_FLOAT and a R8G8B8A8_UNORM_SRGB shared texture built through\n"
                "           D3D11On12 (sh_d12_f16, sh_d12_srgb) and through D3D11 (sh_d11_f16,\n"
                "           sh_d11_srgb) are opened by D3D9Ex as A16B16G16R16F and A8B8G8R8; the sRGB\n"
                "           item also samples the opened texture with SRGBTEXTURE and writes into it\n"
                "           with SRGBWRITEENABLE, both compared against the D3D11 functional-spec\n"
                "           tolerance (all three steps must pass); a D3D9Ex shared A16B16G16R16F\n"
                "           texture is opened by D3D11 (sh_d9_f16). A ninth item shares a B8G8R8A8\n"
                "           MISC_SHARED texture from a D3D11 WARP device (its allocation carries no\n"
                "           RKG_ALLOC_PRIV2) and has D3D9Ex open that handle (sh_open_nopriv): the\n"
                "           open is either rejected (hr printed) or accepted as not CPU-mappable\n"
                "           (basis=no-alloc-priv in the D3D10UMD_D3D9_TRACE log), both recorded;\n"
                "           the item fails only when the texture of this device stops reading back\n"
                "           afterwards. Quadrant pixel bytes are written\n"
                "           and read back byte-exactly. An item is SKIP when D3D9 does not accept the\n"
                "           format as a render-target texture (sh_d12_srgb and sh_d11_srgb on NVIDIA);\n"
                "           two record lines cover DXGI 91 and 93; mutually exclusive with the other modes\n"
                "  -mpo     no visible window, no present; builds a D3D11 device at feature level 9_3 on the\n"
                "           DXGI adapter with the D3D9 adapter's vendor/device id (else its description) and a\n"
                "           11_1/11_0/10_1 control device, then asks on both: IDXGIOutput2::SupportsOverlays\n"
                "           (mpo_support), IDXGIOutput3::CheckOverlaySupport for B8G8R8A8_UNORM,\n"
                "           R8G8B8A8_UNORM, B8G8R8X8_UNORM and NV12 (mpo_check), and IDXGISwapChainMedia::\n"
                "           CheckPresentDurationSupport for 166667, 83333 and 0 us on a 64x64 two-buffer\n"
                "           composition swap chain that is never presented (mpo_pdur); each item passes only\n"
                "           when the two sides return the same answer (no 9_3 device: SKIP; no swap chain\n"
                "           media: SKIP). Also creates a D3D9Ex HAL device with D3DSWAPEFFECT_FLIPEX in a\n"
                "           hidden focus window and releases it (mpo_d9ex passes when the device hr is 0);\n"
                "           mutually exclusive with the other modes\n"
                "  -ropt    no visible window, no present; a D3D11 device at feature level 9_3 on the\n"
                "           DXGI adapter with the D3D9 adapter's vendor/device id (else its description)\n"
                "           plus a 9_3 WARP device. UpdateSubresource on a 64x64 B8G8R8A8 texture, whole\n"
                "           surface and box (8,4)-(40,20) with row pitch 256 and pattern (x,y,x^y,255),\n"
                "           and a box [1024,3072) on a 4096-byte vertex buffer; each is copied to a\n"
                "           staging resource and compared byte by byte (ropt_update_full, _box, _buf).\n"
                "           DiscardResource clears green, discards, clears blue and requires an all-blue\n"
                "           readback with no device removal (ropt_discard). Each item passes only when\n"
                "           both sides match; SKIP when the tested side has no 9_3 device. ropt_conv\n"
                "           records D3D9Ex only: the CONVOLUTIONMONO filter cap, CheckDeviceFormat for\n"
                "           D3DFMT_A1, SetConvolutionMonoKernel 1x1 and 7x7, an A1 CreateTexture (and\n"
                "           ComposeRects when it is creatable) and TestCooperativeLevel; counted as a\n"
                "           pass. Mutually exclusive with the other modes and with -9on12/-warp\n"
                "  -wpftier print the WPF render tier via Windows PowerShell (RenderCapability.Tier);\n"
                "           no D3D9 object is created; mutually exclusive with other modes\n"
                "  -fs      full-screen exclusive; request a maintenance slot on the board first (on the PC\n"
                "           run only -h and -warp -removed, never -fs). Enters fullscreen at the current\n"
                "           display mode (the device is created with a matching D3DDISPLAYMODEEX, which\n"
                "           the runtime requires for Windowed=FALSE), clears the whole screen to one\n"
                "           constant mid gray (128,128,128) and presents/reads it back; switches to\n"
                "           1280x720 and back via ResetEx; minimizes and restores to lose/regain\n"
                "           focus, then ResetEx and rebuilds; sets a gamma ramp once (90%%) and\n"
                "           restores it. Picture: only that single mid gray while in fullscreen, no\n"
                "           per-frame changes, no flashing. At most 5 display switches (enter,\n"
                "           1280x720, back, reset, exit) with at least 3 s between them; the minimize\n"
                "           interval is at least 3 s and gamma set/restore are 3 s apart.\n"
                "           Criteria: fs_window, fs_present, fs_read1, fs_mode720, fs_read2,\n"
                "           fs_modeback, fs_read3, fs_reset, fs_rebuild, fs_gamma, fs_exit; visible;\n"
                "           mutually exclusive with the other modes and with -9on12/-warp\n"
                "  -fsreset windowed device then Reset to fullscreen (TrackMania's path; board only).\n"
                "           Direct3DCreate9 + CreateDevice windowed 640x480, Reset to fullscreen\n"
                "           1920x1080, clear one frame to a constant mid gray (128,128,128) and\n"
                "           Present, then poll TestCooperativeLevel for 10 s and print every change of\n"
                "           its return code, the window/client rect and GetDeviceCaps. Picture: only\n"
                "           that single mid gray, no per-frame changes, no flashing.\n"
                "           Criteria: fr_window, fr_create, fr_reset, fr_present, fr_rect (client rect\n"
                "           is 1920x1080; a borderless fullscreen window's window rect matches the\n"
                "           client rect and both are printed), fr_coop (D3D_OK throughout); visible;\n"
                "           mutually exclusive with the other modes and with -9on12/-warp\n"
                "  -fsgame  -fsreset with TrackMania's device parameters (board only): A8R8G8B8 back\n"
                "           buffer with an automatic D24S8 depth-stencil, then a 10 s game-style loop\n"
                "           at about 30 fps: TestCooperativeLevel, BeginScene, Clear(target|z|stencil)\n"
                "           to the same constant mid gray, EndScene, Present, EVENT query Issue(END)\n"
                "           and GetData(FLUSH) until done. Also prints GetAvailableTextureMem,\n"
                "           GetAdapterIdentifier, CheckDeviceType and CheckDepthStencilMatch.\n"
                "           Picture: only the single mid gray, every frame identical, no flashing.\n"
                "           Criteria: the -fsreset criteria plus fr_loop (every Present D3D_OK and at\n"
                "           least 30 successful frames)\n"
                "  -fsblack black-frame check on TrackMania's shortest per-frame path (board only):\n"
                "           -fsgame's device parameters plus DISCARD_DEPTHSTENCIL, IMMEDIATE and MIXED\n"
                "           vertex processing; Reset to fullscreen 1920x1080, BackBufferCount=1, DISCARD.\n"
                "           For 10 s, each frame: clear a 1920x1080 A8R8G8B8 render-target texture to dark\n"
                "           gray, draw a fullscreen quad sampling it into the back buffer, read the back\n"
                "           buffer's center 64x64 back (source), Present, GetFrontBufferData 3x3 points\n"
                "           (front) and the same 3x3 points from the screen DC (screen); each frame is\n"
                "           classed gray, black or other. Also reads the kernel's DISP_STATE (Escape\n"
                "           0xE03) at the start and end of the judged window and prints the aperture base,\n"
                "           mapped bytes and the MAP/UNMAP counters (record only: the scanout-segment\n"
                "           fill counter these used to be read from no longer exists).\n"
                "           Picture: only dark gray (32,32,32), every frame identical; a remaining black\n"
                "           frame differs from it by about 1.4%% relative luminance (below the WCAG\n"
                "           flash threshold), no bright or alternating colors.\n"
                "           Criteria: the -fsreset criteria plus fb_objects, fb_loop (every Present\n"
                "           D3D_OK, at least 20 frames), fb_source, fb_front, fb_screen (every judged\n"
                "           frame gray; the first 1 s after Reset is not judged), fb_scanout (SKIP: the\n"
                "           scanout-segment fill counter is retired)\n"
                "  -removed no visible window (hidden focus window, no Present to a visible window);\n"
                "           creates a HAL device, a 64x64 A8R8G8B8 offscreen render target, an\n"
                "           EVENT query and a same-size SYSTEMMEM offscreen surface, and waits up to\n"
                "           -rmwait ms for a device removal (trigger the GPU engine reset from\n"
                "           outside). Each poll (~200 ms) first submits one GPU op and waits for it\n"
                "           to finish (ColorFill on the offscreen render target, then the event\n"
                "           query issued and polled to completion with D3DGETDATA_FLUSH, 5 s cap),\n"
                "           then checks CheckDeviceState; every poll line prints all return codes.\n"
                "           Submit-class callbacks reach the driver and observe the removal; with\n"
                "           no call reaching the driver, CheckDeviceState alone stays S_OK. At the\n"
                "           first device-gone code (DEVICEREMOVED/DEVICELOST/DEVICENOTRESET/\n"
                "           DEVICEHUNG/DRIVERINTERNALERROR) the wait ends and the first caller is\n"
                "           printed. rm_removed passes when CheckDeviceState also reports a\n"
                "           gone-class code; if only the offscreen op did, rm_removed FAILs and both\n"
                "           values are printed. Then every entry below is called and its return code\n"
                "           printed, but only two are judged: CheckDeviceState, and GetData with\n"
                "           D3DGETDATA_FLUSH after a new ColorFill on the offscreen render target\n"
                "           (both are documented to return a device-gone code). A judged call that\n"
                "           returns S_OK is a FAIL and its name and code are printed. The other\n"
                "           calls (TestCooperativeLevel, BeginScene, EndScene, Clear, ColorFill,\n"
                "           SetRenderState, CreateTexture, GetRenderTarget, GetRenderTargetData,\n"
                "           Present, Reset) are recorded only: 9Ex keeps TestCooperativeLevel at\n"
                "           S_OK, rendering calls are buffered by the runtime and succeed, and the\n"
                "           documentation does not require a device-gone code from them. Nothing\n"
                "           may crash or hang. If the render target, the query or the SYSTEMMEM\n"
                "           surface cannot be created, one ERROR line is printed; rm_calls then\n"
                "           FAILs because its driver-reaching call is missing. No removal within\n"
                "           the window is SKIP (the PC WARP path cannot trigger removal); mutually\n"
                "           exclusive with the other modes\n"
                "  -usermem no visible window (hidden focus window); D3D9Ex resources whose storage is\n"
                "           application memory (pSharedHandle = memory pointer, D3DPOOL_SYSTEMMEM, one\n"
                "           level, pitch = width * 4): two 37x5 A8R8G8B8 offscreen plain surfaces and one\n"
                "           texture. um_surface: write the source memory, UpdateSurface into a render\n"
                "           target, GetRenderTargetData into the second surface, LockRect(READONLY) and\n"
                "           UnlockRect it (the sync point before the CPU reads), then compare its memory\n"
                "           pixel by pixel (guard bytes after the last row must stay untouched); um_live: write\n"
                "           new values straight into the source memory (no Lock) and copy again - the\n"
                "           driver must read the memory, not a copy taken at creation; um_lock: LockRect\n"
                "           reads the memory contents and values written through the lock land in the\n"
                "           memory; um_texture: user-memory texture, UpdateTexture into a DEFAULT\n"
                "           render-target texture, read back the same way; mutually exclusive with the\n"
                "           other modes; combinable with -9on12/-warp\n"
                "  -pointclip no visible window (hidden focus window); a 256x256 A8R8G8B8 offscreen render\n"
                "           target; fixed-function point sprites (XYZ|DIFFUSE, identity transforms,\n"
                "           POINTSIZE=32, POINTSPRITEENABLE=1): green point A at NDC (0.5,0), blue point B\n"
                "           at NDC (-0.5,0). pc_noclip: CLIPPLANEENABLE=0, both points drawn; pc_clip:\n"
                "           clip plane 0 = (1,0,0,0) enabled, A (fully on the kept side) drawn and B\n"
                "           (fully on the clipped side) not drawn; readback of fixed points. Criteria:\n"
                "           pc_window, pc_create, pc_noclip, pc_clip; mutually exclusive with the other\n"
                "           modes; combinable with -9on12/-warp\n"
                "  -reclaim TrackMania's second frame, shortest form: first a DirectDraw device\n"
                "           (ddraw.dll DirectDrawCreateEx + GetCaps + GetAvailableVidMem, recorded only),\n"
                "           then a plain D3D9 device (Direct3DCreate9, or Direct3DCreate9On12 under\n"
                "           -9on12/-warp) in a visible 256x256 window: A8R8G8B8 back buffer, auto D24S8,\n"
                "           DISCARD, MIXED vertex processing. Frame 0 clears to dark gray and presents;\n"
                "           then 6 cycles, each: create a 1920x1080 A8R8G8B8 render-target texture and\n"
                "           clear it green, create a 512x512 MANAGED texture, LockRect it blue, PreLoad,\n"
                "           StretchRect 64x64 of the green texture to (64,96), draw a 64x64 quad sampling\n"
                "           the blue texture at (128,96), read back three points, Present, release both\n"
                "           textures and wait on an EVENT query (from cycle 2 on the big BOs come back\n"
                "           from the BO cache and are reclaimed). Picture: dark gray (64,64,64), from\n"
                "           cycle 1 on every frame identical (a 64x64 green and a 64x64 blue square),\n"
                "           the last frame held ~1.1 s; one change in total, no flashing.\n"
                "           Criteria: rc_runtime, rc_window, rc_create, rc_frame0, rc_objects, rc_read,\n"
                "           rc_present (every Present D3D_OK); prints rc_umdlog: (record only);\n"
                "           mutually exclusive with the other modes; combinable with -9on12/-warp\n"
                "  -rmwait <ms>  -removed wait window, 5000..600000, default 30000\n"
                "  -t <ms>  watchdog, default 20000 (120000 for -states/-fs, 60000 for -share and\n"
                "           -reclaim, -rmwait + 30000 for -removed)\n"
                "  -h       this help\n"
                "exit codes: 0 = all TEST PASS; 1 = some FAIL; 4 = timeout; 10 = abort(); 64 = usage;\n"
                "            0xC0000005 etc = crash\n",
                PROBE_VERSION);
         return 0;
      } else {
         printf("ERROR: unknown argument \"%s\"\n", a);
         return EXIT_USAGE;
      }
   }
   if (g_9on12 && g_warp) {
      printf("ERROR: -9on12 and -warp cannot be combined\n");
      return EXIT_USAGE;
   }
   if (g_fs && (g_warp || g_9on12)) {
      printf("ERROR: -fs cannot be combined with -9on12/-warp; run -fs on the board only\n");
      return EXIT_USAGE;
   }
   if (g_mpo && (g_warp || g_9on12)) {
      /* 被测侧是 D3D9 驱动接口经 10Level9 层：D3D9On12 下没有这条路径，两边的答案解析不了问题 */
      printf("ERROR: -mpo cannot be combined with -9on12/-warp; run it on the hardware adapter\n");
      return EXIT_USAGE;
   }
   if (g_ropt && (g_warp || g_9on12)) {
      /* 被测侧必须是硬件适配器上的 9_3 设备：-warp 下按适配器标识找到的也是 WARP，两侧就没有对照意义 */
      printf("ERROR: -ropt cannot be combined with -9on12/-warp; run it on the hardware adapter\n");
      return EXIT_USAGE;
   }
   if (g_fsreset && (g_warp || g_9on12)) {
      const char *m = g_fsblack ? "-fsblack" : (g_fsgame ? "-fsgame" : "-fsreset");
      printf("ERROR: %s cannot be combined with -9on12/-warp; run %s on the board only\n", m, m);
      return EXIT_USAGE;
   }
   if (g_sharechild_handle &&
       (g_clear || g_tri || g_ff || g_ff2 || g_states || g_tex || g_const || g_query || g_share || g_mpo || g_ropt ||
        g_fs || g_fsreset || g_removed || g_usermem || g_pointclip || g_reclaim || g_wpftier)) {
      printf("ERROR: -sharechild is an internal child mode and cannot be combined with other modes\n");
      return EXIT_USAGE;
   }
   if (g_clear + g_tri + g_ff + g_ff2 + g_states + g_tex + g_const + g_query + g_share + g_mpo + g_ropt + g_fs +
          g_fsreset + g_removed + g_usermem + g_pointclip + g_reclaim >
       1) {
      printf("ERROR: -clear, -tri, -ff, -ff2, -states, -tex, -const, -query, -share, -mpo, -ropt, -fs, -fsreset, "
             "-removed, -usermem, -pointclip and -reclaim cannot be combined\n");
      return EXIT_USAGE;
   }
   if (g_wpftier && (g_clear || g_tri || g_ff || g_ff2 || g_states || g_tex || g_const || g_query || g_share ||
                     g_mpo || g_ropt || g_fs || g_fsreset || g_removed || g_usermem || g_pointclip || g_reclaim ||
                     g_9on12 || g_warp)) {
      printf("ERROR: -wpftier cannot be combined with other modes\n");
      return EXIT_USAGE;
   }
   if (g_warp)
      g_9on12 = 1; /* -warp 的拿法与 -9on12 相同，只是 D3D12 设备换到软件适配器上 */
   /* -states 有 ST_PHASE_COUNT（21）幅画面，各保持约 1.1 秒，缺省的 20 秒看门狗不够；没给 -t 时放大到 120 秒 */
   if (g_states && !g_timeout_given)
      g_timeout_ms = 120000;
   /* -share 要起子进程（子进程自己最多运行看门狗的时限），缺省 20 秒不够 */
   if (g_share && !g_timeout_given)
      g_timeout_ms = 60000;
   /* -reclaim 每轮建 1920x1080 纹理并读回，x86 程序在板上经模拟层运行，缺省 20 秒留的余量不够 */
   if (g_reclaim && !g_timeout_given)
      g_timeout_ms = 60000;
   /* -fs 要进出全屏、换两次模式、最小化还原与两组 Gamma，每步至少 3 秒，缺省 20 秒不够 */
   if (g_fs && !g_timeout_given)
      g_timeout_ms = 120000;
   /* -fsreset 要建设备、Reset 到全屏，再观察 TestCooperativeLevel 10 秒，缺省 20 秒不够 */
   if (g_fsreset && !g_timeout_given)
      g_timeout_ms = 60000;
   /* -removed 要等外部触发复位：看门狗比 -rmwait 多留 30 秒 */
   if (g_removed && !g_timeout_given)
      g_timeout_ms = g_rmwait_ms + 30000;
   g_mode_name = g_wpftier ? "wpftier"
                 : (g_warp ? "warp"
                           : (g_9on12 ? "9on12"
                                      : (g_mpo ? "mpo"
                                               : (g_ropt ? "ropt"
                                                         : (g_fsblack ? "fsblack"
                                                                      : (g_fsgame ? "fsgame"
                                                                                  : (g_fsreset ? "fsreset"
                                                                                               : "default")))))));

   SetUnhandledExceptionFilter(crash_filter);
   signal(SIGABRT, on_abort);
   CloseHandle(CreateThread(NULL, 0, watchdog, NULL, 0, NULL));

   printf("d3d9probe %s mode=%s\n", PROBE_VERSION, g_mode_name);
   {
      /* 会话号：-clear 要会话 1（可见桌面），板上与电脑都先核对这一行 */
      DWORD sess = 0;
      if (ProcessIdToSessionId(GetCurrentProcessId(), &sess))
         printf("session=%lu\n", (unsigned long)sess);
   }

   if (g_wpftier) {
      run_wpftier();
      return g_fail ? EXIT_FAIL : EXIT_PASS; /* 不建 D3D9 对象，下面的路径都跳过 */
   }

   if (g_9on12) {
      /* 先有 D3D12 设备，D3D9On12 才能接管：板上还没有 D3D12 用户态驱动时，这里的返回码是现状 */
      if (g_warp) {
         IDXGIFactory4 *fac4 = NULL;
         IDXGIAdapter *wad = NULL;
         HRESULT hr = CreateDXGIFactory1(&IID_IDXGIFactory4, (void **)&fac4);
         if (SUCCEEDED(hr))
            hr = fac4->lpVtbl->EnumWarpAdapter(fac4, &IID_IDXGIAdapter, (void **)&wad);
         if (fac4)
            fac4->lpVtbl->Release(fac4);
         test_hr(SUCCEEDED(hr), "warp_adapter", hr);
         if (SUCCEEDED(hr)) {
            g_step = "d3d12_device";
            hr = D3D12CreateDevice((IUnknown *)wad, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&d12);
            wad->lpVtbl->Release(wad);
            test_hr(SUCCEEDED(hr), "d3d12_device", hr);
         }
      } else {
         g_step = "d3d12_device";
         HRESULT hr = D3D12CreateDevice(NULL, D3D_FEATURE_LEVEL_11_0, &IID_ID3D12Device, (void **)&d12);
         test_hr(SUCCEEDED(hr), "d3d12_device", hr);
      }
      if (d12) {
         D3D9ON12_ARGS args;
         memset(&args, 0, sizeof(args));
         args.Enable9On12 = TRUE;
         args.pD3D12Device = (IUnknown *)d12;
         g_step = "runtime_9on12";
         HRESULT hr = Direct3DCreate9On12Ex(D3D_SDK_VERSION, &args, 1, &d9);
         test_hr(SUCCEEDED(hr), "runtime", hr);
         have_d9 = SUCCEEDED(hr) && d9 != NULL;
      } else {
         test_skip("runtime");
      }
   } else {
      g_step = "runtime";
      HRESULT hr = Direct3DCreate9Ex(D3D_SDK_VERSION, &d9);
      test_hr(SUCCEEDED(hr), "runtime", hr);
      have_d9 = SUCCEEDED(hr) && d9 != NULL;
   }

   if (g_fsreset) {
      /* -fsreset 自己建 IDirect3D9（Direct3DCreate9），不依赖上面 Direct3DCreate9Ex 的结果：
         Ex 对象可用时仍按它选适配器，不可用时用 0 号。 */
      if (have_d9)
         pick_adapter(d9);
      run_fsreset();
      code = g_fail ? EXIT_FAIL : EXIT_PASS;
   } else if (!have_d9) {
      /* 没拿到 D3D9 对象：适配器与清屏各判据全部跳过，模块列表照打（板上要看装了什么） */
      test_skip("adapter_enum");
      test_skip("adapter_ident");
      test_skip("caps_hal");
      if (g_clear) {
         test_skip("clear_window");
         test_skip("clear_present");
         test_skip("clear_red");
      } else if (g_tri) {
         test_skip("tri_window");
         test_skip("tri_decl");
         test_skip("tri_tokens");
         skip_tri_groups();
      } else if (g_ff) {
         test_skip("ff_window");
         test_skip("ff_texobj");
         test_skip("ff_state");
         test_skip("ff_draw1");
         test_skip("ff_read1");
         test_skip("ff_draw2");
         test_skip("ff_read2");
         test_skip("ff_draw3");
         test_skip("ff_read3");
         test_skip("ff_draw4");
         test_skip("ff_read4");
      } else if (g_ff2) {
         test_skip("ff2_window");
         test_skip("ff2_texobj");
         test_skip("ff2_state");
         ff2_skip_phases(0);
      } else if (g_const) {
         test_skip("cn_window");
         test_skip("cn_shaders");
         test_skip("cn_decl");
         test_skip("cn_buffers");
         test_skip("cn_state");
         cn_skip_phases(1);
      } else if (g_states) {
         test_skip("st_window");
         test_skip("st_texobj");
         test_skip("st_extobj");
         test_skip("st_state");
         st_skip_phases(0);
      } else if (g_tex) {
         test_skip("tx_window");
         test_skip("tx_texobj");
         test_skip("tx_rtexobj");
         test_skip("tx_cvtexobj");
         test_skip("tx_strobj");
         test_skip("tx_state");
         test_skip("tx_draw1");
         test_skip("tx_read1");
         test_skip("tx_draw2");
         test_skip("tx_read2");
         test_skip("tx_draw3");
         test_skip("tx_read3");
         test_skip("tx_draw4");
         test_skip("tx_read4");
         test_skip("tx_draw5");
         test_skip("tx_read5");
         test_skip("tx_draw6");
         test_skip("tx_read6");
         test_skip("tx_draw7");
         test_skip("tx_read7");
      } else if (g_query) {
         test_skip("q_window");
         q_skip_rest();
      } else if (g_share) {
         test_skip("sh_window");
         test_skip("sh_create");
         test_skip("sh_self");
         test_skip("sh_child");
         test_skip("sh_d3d11");
         test_skip("sh_d3d9");
      } else if (g_mpo) {
         test_skip("adapter_enum");
         test_skip_reason("mpo_level", "no-direct3d9");
         test_skip_reason("mpo_support", "no-direct3d9");
         test_skip_reason("mpo_check", "no-direct3d9");
         test_skip_reason("mpo_pdur", "no-direct3d9");
         test_skip_reason("mpo_d9ex", "no-direct3d9");
      } else if (g_ropt) {
         test_skip_reason("ropt_update_full", "no-direct3d9");
         test_skip_reason("ropt_update_box", "no-direct3d9");
         test_skip_reason("ropt_update_buf", "no-direct3d9");
         test_skip_reason("ropt_discard", "no-direct3d9");
         test_skip_reason("ropt_conv", "no-direct3d9");
      } else if (g_fs) {
         test_skip("fs_window");
         fs_skip_rest();
      } else if (g_removed) {
         test_skip("rm_window");
         rm_skip_rest();
      } else if (g_usermem) {
         test_skip("um_window");
         um_skip_rest();
      } else if (g_pointclip) {
         test_skip("pc_window");
         test_skip("pc_create");
         test_skip("pc_noclip");
         test_skip("pc_clip");
      } else if (g_reclaim) {
         test_skip("rc_runtime");
         test_skip("rc_window");
         test_skip("rc_create");
         rc_skip_rest();
      } else {
         test_skip("create_hal");
      }
      list_modules();
      result(EXIT_FAIL, 0);
      code = EXIT_FAIL;
   } else {
      /* 先选适配器：各子命令都在 g_adapter 上建设备（缺省模式的 check_adapters 照旧逐个试） */
      pick_adapter(d9);
      if (g_clear) {
         /* -clear 用自己的可见窗口运行清屏与读回，不走隐藏焦点窗口与 check_adapters */
         run_clear(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_tri) {
         /* -tri 用自己的可见窗口运行四组着色器与读回，与前一项相同 */
         run_tri(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_ff) {
         /* -ff 用自己的可见窗口运行四相固定功能三角形与读回，与前一项相同 */
         run_ff(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_ff2) {
         /* -ff2 用自己的可见窗口运行八相固定功能画面与读回，与前一项相同 */
         run_ff2(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_states) {
         /* -states 用自己的可见窗口运行各相状态画面与读回，与前一项相同 */
         run_states(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_tex) {
         /* -tex 用自己的可见窗口运行七相纹理采样与读回，与前一项相同 */
         run_tex(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_const) {
         /* -const 用自己的可见窗口运行六相常量、实例化与多流画面与读回，与前一项相同 */
         run_const(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_query) {
         /* -query 用自己的可见窗口运行一帧画面与六个查询，与前一项相同 */
         run_query(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_share) {
         /* -share 用隐藏焦点窗口运行共享纹理的四个方向，与前一项相同 */
         run_share(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_mpo) {
         /* -mpo 不显示窗口、不交帧：两个 D3D11 设备问叠加与呈现时长，另建一个 D3D9Ex 设备 */
         run_mpo(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_ropt) {
         /* -ropt 不显示窗口、不交帧：两个 9_3 D3D11 设备做上传与丢弃的对照，另记录 D3D9Ex 的两项 */
         run_ropt(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_fs) {
         /* -fs 用自己的全屏窗口运行进出全屏、换模式、失去焦点后重建与 Gamma，与前一项相同 */
         run_fs(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_removed) {
         /* -removed 用隐藏焦点窗口等设备移除，只判各入口的返回码，与前一项相同 */
         run_removed(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_usermem) {
         /* -usermem 用隐藏焦点窗口运行用户内存资源的四项读回，与前一项相同 */
         run_usermem(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_pointclip) {
         /* -pointclip 用隐藏焦点窗口与离屏渲染目标运行点精灵加裁剪面的两相读回，与前一项相同 */
         run_pointclip(d9);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_reclaim) {
         /* -reclaim 自己建普通 IDirect3D9（游戏的入口，托管纹理只在非 Ex 设备上可用）；上面的 Ex 对象
            只用来选适配器。-9on12/-warp 时把同一个 D3D12 设备交给 Direct3DCreate9On12 */
         run_reclaim(d12);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else if (g_sharechild_handle) {
         /* 内部参数：父进程 -share 起的子进程，只按共享句柄打开并读回 */
         run_sharechild(d9, (HANDLE)(uintptr_t)g_sharechild_handle);
         code = g_fail ? EXIT_FAIL : EXIT_PASS;
      } else {
         focus = make_focus_window();
         if (!focus) {
            /* 没有焦点窗口就建不了设备；模块列表照打。计一次 FAIL，fail= 才与退出码 1 一致（原因见上面 ERROR 行） */
            printf("ERROR: CreateWindowExA for the focus window failed gle=%lu\n", (unsigned long)GetLastError());
            ++g_fail;
            test_skip("adapter_enum");
            test_skip("adapter_ident");
            test_skip("caps_hal");
            test_skip("create_hal");
            list_modules();
            result(EXIT_FAIL, 0);
            code = EXIT_FAIL;
         } else {
            /* check_adapters 内部打适配器各判据、模块列表与 RESULT 行 */
            check_adapters(d9, focus);
            code = g_fail ? EXIT_FAIL : EXIT_PASS;
            DestroyWindow(focus);
         }
      }
      d9->lpVtbl->Release(d9);
   }
   if (d12)
      d12->lpVtbl->Release(d12);
   return code;
}
