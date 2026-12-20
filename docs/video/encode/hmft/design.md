# 硬件 MFT 的设计

本文件写硬件 MFT 的构建档：开关、meson 参数与每个取舍的理由、工具链、产物与 `source.txt`、依赖核对，以及设计选择。Media Foundation 的系统规则见 [platform.md](platform.md)，探针与判据见 [testing.md](testing.md)。

## 概述

上游的 Media Foundation 编码前端由两部分组成：

```
应用（Sink Writer、Media Foundation 的变换枚举）
        │ 激活 MFT：COM 类工厂 → IMFTransform
        ▼
%13%\msh264enchmft.dll、msh265enchmft.dll（上游 targets/mediafoundation，每种编码一个 DLL）
        │ 前端 frontends/mediafoundation：设备管理器、输入输出类型、码率控制、事件
        ▼
D3D12 设备与 VIDEO_ENCODE 队列 → d3d12 gallium 驱动 → 编码核
```

- 前端要的是 D3D12 设备与 `D3D12_FEATURE_VIDEO_ENCODER_CODEC` 报告支持的编码（`frontends/mediafoundation/mfd3dmanager.cpp` 的 `MFD3D12DeviceManager`）。编码能力由 d3d12 gallium 驱动报出，MFT 经它使用编码核。本项目对前端与 d3d12 驱动的改动只有下文"本项目对上游前端与 gallium D3D12 的改动"一节列出的几项。
- 本小模块的代码只有构建档。`mesa/build.ps1` 的 `-Hmft` 从 `-Src` 指的上游源码原样编出两份 DLL 与它们的依赖，放进 `mesa/out/<时间>-hmft/<架构>/`。
- 端到端编码探针 `hmftenc.exe` 见[测试](testing.md)；注册与打包见 [MFT 注册](../registration/README.md)。

## 构建档

### 开关与接收的架构

```
pwsh -NoProfile -File mesa\build.ps1 -Hmft -Arch arm64|x64|x86 -Src <mesa 源码树> -BuildDir <构建目录>
```

| 项 | 取值 |
|---|---|
| 缺省构建目录 | `build\hmft-<arch>`，与主档、`-Gl`、`-D3d10umd`、`-D3d12` 各档的目录分开 |
| 互斥 | 与 `-Gl`、`-D3d10umd`、`-D3d12` 不能同时给 |
| 接收的架构 | `x64`、`arm64`、`x86` |
| 拒绝的选项 | `-Test`、`-DriverDir` |

- 另立一档而不在主档上加选项：主档带 `-Dpanthor-win=enabled`，会让 `HAVE_LIBDRM` 全局定义；MFT 不要 PanVK，也不要 `pan-precomp-dir` 与 `panthor-win-shim-dir`。`-D3d12` 档同样是主档的变体、照编 PanVK，与本档的参数组没有共同项。
- x86 见[硬件 MFT 的 x86 版](../mft-x86/README.md)：32 位进程里的 MFT 经 32 位 D3D12 用户态驱动（`rk3588gpu_umd12_x86.dll`）创建 D3D12 设备。x86 的交叉文件、实体文件名与 32 位注册的位置写在该目录。
- 拒绝 `-Test`：本档不编 mesa 单测（见下节 `-Dbuild-tests=false`）；上游的 MFT 单测要 gtest，且只在本进程里建 MFT，不经过系统的注册与选择路径。
- 拒绝 `-DriverDir`：本档不编读共享契约头的代码。共享契约头是 D3D12 用户态驱动（`rk3588gpu_umd12.dll`）要的，MFT 不经它。
- 只核 `tracewpp` 在 `PATH` 里：上游前端在编译期用 WDK 的 `tracewpp` 预处理 WPP 跟踪宏。`vcvarsall` 把 `Windows Kits\10\bin\10.0.26100.0\x64` 放进 `PATH`；取不到时脚本停止，并写出期望的路径。

### meson 参数

参数以 `-Gl` 档那一组为底（vulkan 驱动为空、`-Dpanthor-win=disabled`、`-Dmesa-clc=auto`、不传 panfrost 的两个目录选项），其余按下表换：

| 参数 | 取值 | 理由 |
|---|---|---|
| `-Dplatforms=windows` | 与各档相同 | 只用 Windows 平台 |
| `-Dvulkan-drivers=` | 空 | 本档不编 PanVK：MFT 经 d3d12 gallium 驱动使用编码核 |
| `-Dgallium-drivers=d3d12` | 只这一种 | 上游 mediafoundation 前端要求 `gallium-d3d12-video`（根 `meson.build` 的 `_mediafoundation_drivers`）；d3d12 驱动是唯一满足它的驱动 |
| `-Dgallium-d3d12-video=enabled` | 打开 | 编码走 d3d12 的视频路 |
| `-Dgallium-d3d12-graphics=disabled` | 关闭 | 关掉图形就不链 DXIL 编译器（`drivers/d3d12/meson.build` 的 `libd3d12_deps` 只在图形打开时加 `idep_libdxil_compiler`），`d3d12_context_common.cpp` 也不建 DXIL 校验器，运行时不去找 `DXIL.dll`；VEPU580 不用图形管线 |
| `-Dvideo-codecs=h264enc,h265enc` | 两种编码 | 只做 H.264 与 HEVC；VEPU580 不编 AV1 |
| `-Dgallium-mediafoundation=enabled` | 打开 | 编上游前端 |
| `-Dmediafoundation-codecs=h264enc,h265enc` | 两种编码 | 每种编码一个 DLL；列出的编码必须同时在 `video-codecs` 里（`frontends/mediafoundation/meson.build` 的循环核这一项） |
| `-Dmediafoundation-store-dll=false` | 关 | 非商店版 DLL，与上游 CI 的桌面版相同 |
| `-Dgallium-mediafoundation-test=false` | 关 | 见"开关与接收的架构"的 `-Test` 一条 |
| `-Dopengl=false` | 关 | 本档不出 GL |
| `-Dbuild-tests=false` | 关 | 本档没有要运行的 mesa 单测 |
| `-Dllvm=disabled`、`-Dmesa-clc=auto`、`-Dprecomp-compiler=system` | 与 `-Gl` 档相同 | d3d12 视频路不需要 LLVM；`-Gl` 档用系统 `mesa_clc` |
| `-Dshader-cache=disabled`、`-Dzlib=disabled`、`-Dzstd=disabled`、`-Dexpat=disabled`、`-Dxmlconfig=disabled` | 与各档相同 | 本档不用着色器缓存与这些库 |
| `-Dgallium-va=disabled`、`-Dvulkan-layers=`、`-Dtools=`、`-Dmicrosoft-clc=disabled`、`-Dspirv-to-dxil=false`、`-Dspirv-tools=disabled` | 与各档相同 | 本档不做这些目标 |

### 工具链

本档用 MSVC（`cl`、`link`、`lib`、`rc`），不用本项目其余 mesa 档的 clang-cl。其余各档的工具链与参数不受本档影响。

- 理由：上游前端依赖 MSVC 对联合体 `= {}` 的初始化行为。`frontends/mediafoundation/context.h` 的 `DX12EncodeContext` 用联合体 `encoderPicInfo` 保存三种编码的图片描述（首个成员 `struct pipe_picture_desc base`，其后 `h264enc`、`h265enc`、`av1enc`），写作 `= {}`。MSVC 把整个联合体清零；clang-cl 19 只清零第一个成员，其余存储保留原值（`/O2` 与 `/Od` 相同，用一个只含同样写法的小程序在两个编译器下比对得出）。
- 后果：HEVC 路径在 `frontends/mediafoundation/encode_hevc.cpp` 里给 SPS 的 VUI 段置 `bitstream_restriction_flag = 1`，但不给同一段的 `min_spatial_segmentation_idc` 等字段赋值。clang-cl 编出的 DLL 读到不定值，d3d12 码流写入器 `d3d12_video_encoder_bitstream::put_bits` 的 `assert` 失败，进程中止。MSVC 编出的 DLL 读到零，即这些字段的缺省值。
- 依据：上游 CI 用 MSVC 编这个前端（`.gitlab-ci/windows/mesa_build.ps1`）。本档照它取 `--buildtype=release -Db_vscrt=mt`：`/MT` 静态链接 C 运行库，产物不依赖 VC++ 运行库。
- `assert` 关闭（`-Db_ndebug=true`），与上游 CI 的 `-Db_ndebug=false` 不同。MFT 由 Edge、OBS 一类应用进程装载。上游的错误路径不靠 `assert` 也返回失败：例如 `drivers/d3d12/d3d12_video_enc.cpp` 的 `d3d12_video_encoder_get_feedback` 发现 GPU 返回的 `EncodeErrorFlags` 不为零 或写出 0 字节时，先把 `encode_result` 置为 `PIPE_VIDEO_FEEDBACK_METADATA_ENCODE_FLAG_FAILED` 再返回，其后的 `assert(false)` 只用于调试。打开 `assert` 时，静态 CRT 在应用进程里把这次失败显示成模态消息框（`Assertion failed!`），随后中止进程；关闭后应用收到编码失败的事件。
- 关闭 `assert` 后，只在 `assert` 里使用的局部变量触发 MSVC 的 C4189。上游根 `meson.build` 对 MSVC 无条件加 `/we4189`（视为错误），而 `b_ndebug` 时只对 gcc 一类编译器加 `-Wno-unused-variable` 与 `/wd4189`。脚本给本档传 `-Dc_args=['/wd4189']` 与 `-Dcpp_args=['/wd4189']` 补上 MSVC 的这一项；用户的 `c_args` 排在项目参数之后，`/wd4189` 覆盖 `/we4189`。
- 不改这处上游源码：在上游头文件里补清零也能修正这处读数，但本项目没有为这处读数改上游源码；用上游 CI 的工具链时不需要改。
- 机器配置文件：
  - x64：`cross/win-x64-msvc.ini`（原生构建，`vcvarsall x64`）。`cl`、`link`、`lib`、`rc` 按名字取 `PATH` 上的一份。
  - ARM64：`cross/aarch64-msvc.txt`（交叉构建，`vcvarsall x64_arm64`）。`PATH` 前面是 `Hostx64\arm64` 的交叉编译器，按名字取到的 `cl`、`link`、`lib` 生成 ARM64 代码。
  - ARM64 构建时 build 机的配置 `cross/build-x64-msvc.txt`：meson 也探测 build 机编译器，而 `x64_arm64` 环境里 `PATH` 上的 `cl` 是交叉编译器、`LIB` 只有 ARM64 库。这个文件用全路径取 `Hostx64\x64` 的 `cl`、`link`，并用 `/LIBPATH` 给出 x64 的库目录。本档没有在 build 机上运行的 C/C++ 目标，build 机编译器只用于探测。
- 本档显式给出 `c_args` 还有一个作用：`meson setup --wipe` 沿用构建目录 `meson-private/cmd_line.txt` 里存过的 `-D` 选项，显式给出后以前存过的编译参数不再生效。
- `-Dgallium-drivers=d3d12` 使 `with_gallium=true`，meson 要 `win_flex`、`win_bison`；脚本同 `-Gl` 档把 `C:\winflexbison` 补进 `PATH`。
- 版本资源由 meson 的 `windows.compile_resources` 用 SDK 的 `rc.exe` 编。资源版本是 `1.0.8.0`（上游 `targets/mediafoundation/meson.build` 的四段常量）；打包时由垫片的 `-FileVersion` 盖成驱动包版本。
- 上游 `targets/mediafoundation/target.c` 经 `target-helpers/sw_helper.h` 把 `struct pipe_screen_config` 声明在函数原型里；MSVC 接受这一写法，不需要前置声明。

### 产物与 `source.txt`

| 项 | 取值 |
|---|---|
| 构建目录里的产物 | `<构建目录>\src\gallium\targets\mediafoundation\msh264enchmft.dll`、`msh265enchmft.dll`，有 `.pdb` 时一并 |
| 输出目录 | `mesa\out\<yyyyMMdd-HHmmss>-hmft\<arch>\`，同一构建的两份 DLL（与 `.pdb`）放一处 |
| `source.txt` | 五行：`src`、`head`、`dirty`、`arch`、`builddir`，格式与 `-D3d12` 档、`mesa/x4-panfrost.ps1` 相同 |
| 脚本的输出 | 每份 DLL 一行 `产物：<输出目录>\<名>（<n> 字节）`，末行 `产物：<输出目录>；source.txt：head <提交>，dirty <n> tracked file(s) modified` |

- DLL 名由 `targets/mediafoundation/meson.build` 的 `'ms' + codec + 'hmft'` 生成：`codec` 是 `h264enc`、`h265enc`，名字是 `msh264enchmft`、`msh265enchmft`。
- `-Target` 非空时（调试用）只编指定目标，两份 DLL 都在时照样复制；缺一份时不停止，因为调试目标可能不含它。
- 输出目录名带时间戳：`mesa\out` 由各次构建共用，打包脚本按 `source.txt` 的 `head` 与 `dirty` 两行核对产物来自当前的提交和未修改的源码树。
- 增量：构建目录已配置（有 `build.ninja`）就不再 `meson setup`，`meson compile` 只重编改过的源文件。WPP 预处理一步每次都重新运行（`mediafoundation_wpp_preprocess` 的 `build_always_stale`），但不重编 C/C++ 文件。
- 换工具链（例如构建目录以前由别的编译器配置）时给 `-Clean`：`meson setup --wipe` 清空构建目录后重新探测编译器，之后全量编译。

### 依赖核对

`dumpbin /dependents` 的读数（ARM64 与 x64、两份编码的 DLL 相同）：`api-ms-win-core-winrt-string-l1-1-0.dll`、`api-ms-win-core-winrt-error-l1-1-0.dll`、`MFPlat.DLL`、`d3d12.dll`、`dxgi.dll`、`api-ms-win-core-synch-l1-2-0.dll`、`KERNEL32.dll`、`SHELL32.dll`、`ole32.dll`、`OLEAUT32.dll`、`ADVAPI32.dll`。

- C 运行库由 `/MT`（`b_vscrt=mt`）静态链接，依赖里没有 `api-ms-win-crt-*`，也没有 `VCRUNTIME140.dll`、`MSVCP140.dll`。
- 没有 `DXIL.dll`、`dxcompiler.dll`（图形关闭，不建 DXIL 校验器）。
- 没有 `dxcore.dll`：`targets/mediafoundation/meson.build` 的 `cpp.find_library('dxcore')` 只为链接通过；前端只用 `<dxcore.h>` 里的类型与 GUID，链接器把未用的导入丢掉 [推断]。
- 导出恰好 5 个：`DllCanUnloadNow`、`DllGetActivationFactory`、`DllGetClassObject`、`DllRegisterServer`、`DllUnregisterServer`（`targets/mediafoundation/dx12enchmft.def`）。`dumpbin /headers` 的两条：ARM64 两份 `AA64 machine (ARM64)`，x64 两份 `8664 machine (x64)`。

## 上游前端与本驱动的编码能力

MFT 的 DLL 里带有上游 mesa 的 d3d12 驱动，MFT 对驱动的能力查询都经它发出。下表各项查询的取值写在上游源码里，应用与 `hmftenc` 的设置改变不了它们；本驱动按表回答。

| 上游发出的查询 | 取值 | 本驱动的回答 |
|---|---|---|
| 每轮能力查询里的综合查询（第 45 类） | GOP `GOPLength` 1、`PPicturePeriod` 0、POC 类型 0、两个长度位 0；CQP 25；60/1；`FULL_FRAME`；4096×2304；`MaxReferenceFramesInDPB` 1 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:600-640] | 支持：这个 GOP 表示每帧都是帧内帧，编码库编非 IDR 的帧内帧（见[D3D12 视频编码的平台规则](../../d3d12-video/encoder/platform.md)的"全帧内的 GOP"）。H.264 一支不采用这次查询的结论 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:1592-1594]；HEVC 一支采用 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:1891] |
| 子区域方式枚举（第 38 类） | 模式 4、3、2、1 各一次 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp:524-588] | 都不支持。上游随后按一帧一片编码 |
| 码率模式枚举（第 36 类） | `QVBR`（取值 4）[参考: mesa/src/mesa-26.0.8/src/gallium/frontends/mediafoundation/encoder_capabilities.cpp:67-69] | 不支持。上游的 `Quality` 模式用 CQP 实现，不使用 `QVBR` |
| 建编码器之后的每一次综合查询（第 45 类） | `MaxReferenceFramesInDPB` 取编码标准的上限：H.264 16、HEVC 15，与每帧实际引用的参考数无关 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_enc.cpp:1922-1923] | 不以它判支持，规则与依据见[D3D12 视频编码的平台规则](../../d3d12-video/encoder/platform.md)的"综合查询的 `MaxReferenceFramesInDPB`"。驱动拒绝这次查询时，MFT 在设输出类型时返回 `E_FAIL`（`0x80004005`） |

每帧的综合查询与编码调用：

| 上游发出的调用 | 取值 | 本驱动的回答 |
|---|---|---|
| 每帧的第一次综合查询（第 45 类） | 码率标志 `ENABLE_EXTENSION1_SUPPORT` 与 `ENABLE_QUALITY_VS_SPEED`（合 `0xc0`）、`CQP1` 16 字节、`QualityVsSpeed` 0 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_enc_h264.cpp 的 `d3d12_video_encoder_update_current_rate_control_h264`] | 不支持（`RATE_CONTROL_CONFIGURATION_NOT_SUPPORTED`，`SupportFlags` 0）：编码核没有质量档 |
| 同一帧的第二次综合查询 | 上游去掉驱动没有报告的码率标志后再查：标志 0、`CQP` 12 字节 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_enc.cpp 的 `d3d12_video_encoder_negotiate_requested_features_and_d3d12_driver_caps`] | 支持 |
| `EncodeFrame`，IDR 帧 | GOP 30/1、POC 类型 2、两个长度位 4 与 5；CQP 26/0/0；`FULL_FRAME`；L0、描述符与参考表为空；`USED_AS_REFERENCE_PICTURE` | 录制 |
| `EncodeFrame`，P 帧 | L0 1 项、描述符 2 条、`NumTexture2Ds` 2、`pSubresources` 为空；首个 P 帧的序列标志是 `RATE_CONTROL_CHANGE`（P 的 QP 由 0 变为 26） | 录制；参考取 L0 的下标所指的描述符 |
| 码流缓冲与起点 | 回读属性的自定义堆，256 KiB 以上；起点是主机写好的 AUD、SPS、PPS 的长度按 `CompressedBitstreamBufferAccessAlignment` 取整 | 起点为 8 的倍数；片写在起点处，不改动起点之前的字节 |
| 解析元数据 | 在另一条 `video_encode` 队列上，等编码队列的栅栏；读缓冲的第 0 个子区域 | 96 字节，子区域 1 个，`bStartOffset` 0 |

- SPS、PPS 与 AUD 由上游 d3d12 驱动写（`d3d12_video_encoder_bitstream_builder_h264.cpp`），片头与片数据由编码核写，两者的公共字段按 D3D12 规范取固定值：`pic_init_qp` 26、两个色度偏移 0、`deblocking_filter_control_present_flag` 1、`direct_8x8_inference_flag` 1、参考表长度 1。
- 上游缺省不开环路滤波（`m_uiEnableInLoopBlockFilter` 0），驱动报告支持 `DISABLE_ALL_SLICE_BLOCK_EDGES` 时片头的 `disable_deblocking_filter_idc` 是 1。
- 软件样本的输入纹理由系统的样本分配器建：NV12、一个 mip、一层、没有资源标志、缺省堆，宽高等于输入类型的宽高（本机以 `MFCreateVideoSampleAllocatorEx` 与 D3D12 设备管理器在三种适配器上实测相同）。
- 应用设了 QP 上下限时，每帧的第一次查询返回 `SupportFlags` 0，上游随之去掉 `ENABLE_QP_RANGE`：QP 上下限在这一前端下不生效。

HEVC 的 MFT 在未改的上游源码上不能建立：上游按六组固定的 CU、TU 与变换层次深度枚举 [参考: mesa/src/mesa-26.0.8/src/gallium/drivers/d3d12/d3d12_video_screen.cpp 的 `d3d12_video_encode_get_hevc_codec_support`]，没有一组是编码核固定的 CU 8～64、TU 4～32、深度 0。本项目在六组之后补上这一组，见下文"本项目对上游前端与 gallium D3D12 的改动"一节的"HEVC 配置探测补第七组"。

建立阶段读三遍能力：`MFT_MESSAGE_SET_D3D_MANAGER` 里一遍，`SetOutputType` 里两遍。每遍有 33 次查询让上游 d3d12 驱动向本驱动重做一整轮能力查询（查询量与耗时见 [testing.md](testing.md) 的"失败、超时与崩溃"）。

## 本项目对上游前端与 gallium D3D12 的改动

以下各项是本项目在上游 MFT 前端（`frontends/mediafoundation`）与 gallium D3D12 视频编码（`drivers/d3d12`）上的改动。改动沿用上游的接口、错误处理宏与日志写法，便于单独整理交上游。约束是 `pipe_video_codec` 的公共签名与结构不变，驱动侧只新增自己的查询入口。每项注明上游主线的状态（只读副本 `ext-src/mesa-main`）。

### 第一次录制列表关闭失败同步返回给前端

- 改了什么：
  - `d3d12_video_encoder` 保存最近一次 `d3d12_video_encoder_flush` 中关闭录制命令列表（`ID3D12VideoEncodeCommandList::Close`）的结果，新增查询入口 `d3d12_video_encoder_get_last_flush_result`（`d3d12_video_enc.h`、`d3d12_video_enc.cpp`）。
  - 媒体基础前端在 `ProcessInput` 的 `flush()` 之后同步取回该结果（`mftransform.cpp`）。失败时销毁该帧在 `end_frame` 取得的栅栏引用、不把帧入队，直接返回关闭的原始 HRESULT。
- 为什么：`pipe_video_codec::flush` 返回 `void`，且所有驱动共用这一签名；关闭失败的 HRESULT 只被写进帧的反馈结构（`encode_result` 标志），带不出具体错误码。帧的反馈结构同样不改：它只有 `encode_result` 标志位，没有存放 HRESULT 的字段。改动前第一次 `ProcessInput` 先回 `S_OK`，第二次 `begin_frame` 的 `Reset` 重现同一错误，前端最终在空栅栏检查处回 `MF_E_UNEXPECTED`，看不到运行时的原始错误。取回走驱动自己的入口；媒体基础前端本来已引用 d3d12 驱动的公开头文件，这里另引入 `d3d12_video_enc.h`。第二次 `begin_frame` 的复位检查保留，作为防御。
- 上游主线：`flush` 仍无返回值，`ProcessInput` 仍在空栅栏检查处回 `MF_E_UNEXPECTED`。

### 关闭失败的帧不留下待完成的提交

- 改了什么：`flush` 的失败路径清除 `m_bPendingWorkNotFlushed`。
- 为什么：关闭失败时没有 `ExecuteCommandLists`，也没有 `Signal`，该帧的完成栅栏停在 0、不会完成。`d3d12_video_encoder_destroy` 会因待提交标记再调一次 `flush`，随后 `d3d12_video_encoder_sync_completion` 在这个栅栏上无限等待，清理因此挂住。清除标记后销毁不再等这一次不会完成的栅栏。
- 上游主线：同处仍保留待提交标记，销毁路径的无限等待仍在。

### 没有完成栅栏的帧不等待

- 改了什么：工作线程（`mftransform.cpp` 的 `xThreadProc`）先判断帧是否取得完成栅栏（`pAsyncFence`）。没有栅栏的帧跳过共享栅栏的打开、切片等待与全帧等待，直接释放并推进队列，仍然设置 `m_eventInputDrained`；首次丢弃写一条原因（帧号、是否在 flush、栅栏为空），结束时写总数。正常帧的等待次序不变。`Shutdown` 的次序（置标志、`OnFlush`、`CleanupEncoder`）不变。
- 为什么：结束帧因编码或复位失败没有交出栅栏时，任何一次无限等待都会挂住 `Shutdown → OnFlush`，清理无法在看门狗之前结束。关闭失败的帧在 `ProcessInput` 已不入队，这里的判断是防御。
- 有意不跳过的情形：flush 期间丢弃、但已经成功提交的帧仍等待完成栅栏。这类栅栏会发出信号，提前返回会在 GPU 完成之前释放仍在使用的输入、参考与码流资源。
- 上游主线：帧取得栅栏后在 `if( pAsyncFence )` 内无条件无限等待，仍不区分失败与 flush 状态；清理的无限等待仍在。

### D3D11 输入路径的栅栏等待值与提交

- 改了什么：
  - `PrepareForEncode`（`encode.cpp`）把一帧的输入就绪栅栏值记在一处（`inputReadyFenceValue`）：编码器的输入栅栏，与开启两遍编码时降采样 blit 的输入等待，都用这个值。
  - 两条 D3D11 输入路径（直接打开应用的共享纹理，以及拷进自建的共享纹理再打开）在 `Signal` 之后补一次立即上下文的 `Flush`，`Signal` 的返回码纳入检查。
  - 共享栅栏为空（`m_pPipeFenceHandle`）时该帧回 `MF_E_UNEXPECTED`，不再按没有等待的方式提交。
- 为什么：降采样 blit 的输入等待值原先取局部变量 `pipeEncoderInputFenceHandleValue` 的初值 0，而这条栅栏是时间线栅栏、按值等，0 在建立时就已达成，blit 因此在 D3D11 一侧写出输入之前就读，编进去的是上一帧或尚未写出输入的内容。D3D11 的 `Signal` 排在立即上下文的命令批里，批没提交时 D3D12 编码队列等的那个值不会到达，提交权在应用一侧，前端补一次 `Flush` 让这一批立刻上 GPU。栅栏为空时驱动侧跳过等待（`d3d12_video_encoder_flush` 只在 `in_fence` 非空时排 `Wait`），编码读到纹理当时的任何内容，因此改为让该帧失败。
- 上游主线：同一段代码仍把 blit 的输入等待值写成局部初值 0，`Signal` 之后不 `Flush`，返回值不检查，栅栏为空时照旧提交。
- 回归单测：`hmft_d3d11_input_test.cpp` 的 `VerifyD3D11InputCopyPath` 只核帧数进出与不挂起（D3D11 设备管理器、每帧一张只带 `D3D11_BIND_RENDER_TARGET` 的 NV12 纹理，走拷贝面这一路）。两遍编码的开关 `CODECAPI_AVEncVideoRateControlFramePreAnalysis` 在这台机器的编码能力里不支持、设值返回 0x80070057，降采样 blit 这一路在电脑上开不起来：把上面的 `inputReadyFenceValue` 改回初值 0，这条单测仍然通过。因此拦住 blit 的等待值要靠上板：`hmftenc -input gpu`（D3D11 输入逐帧判读）与 `D3D-PRES-CAPT:record-hwenc`。

### HEVC 配置探测补第七组

- 改了什么：`d3d12_video_encode_get_hevc_codec_support`（`d3d12_video_screen.cpp`）在六组固定配置之后增加第七组：最小与最大 CU 为 8×8、64×64，最小与最大 TU 为 4×4、32×32，两个变换层次深度均为 0；组数由 6 改为 7。前六组的取值与次序不变，因此在接受前六组之一的显卡上先命中的结果不变。
- 为什么：编码核只接受这一组配置。驱动侧的核对在 `d3d12_video_enc_rule_hevc_config` 与 `venc_d3d12_hevc_ps`：最小 CU 8×8、最大 CU 64×64、最小 TU 4×4、最大 TU 32×32、两个变换层次深度均为 0，其余取值都拒绝。上游的六组都不合这一组，本驱动逐组返回不支持；HEVC 的 `CodecSupportLimits` 是调用方请求的配置，驱动对不匹配的配置返回不支持是正确行为，但前端据此认为本驱动没有 HEVC 编码能力，HEVC 的 MFT 无法建立。因此在前端补上本驱动接受的这一组。不改驱动去接受 `maxCU=32` 或深度 2：没有硬件依据。
- 上游主线：`ext-src/mesa-main` 的主线源码仍为六组，没有这一组 [参考: ext-src/mesa-main/src/gallium/drivers/d3d12/d3d12_video_screen.cpp 的 `d3d12_video_encode_get_hevc_codec_support`]。
- 参数集写法的核对结论：`d3d12_video_encoder_bitstream_builder_hevc.cpp` 不需要另改。写 SPS 的字段取自建编码器时的编码配置：`d3d12_video_encoder_convert_hevc_codec_configuration` 把序列参数里的最小与最大 CU、TU 换算成这一配置，`build_sps` 再由它计算 `log2_min_luma_coding_block_size_minus3`、`log2_diff_max_min_luma_coding_block_size`、`log2_min_transform_block_size_minus2`、`log2_diff_max_min_transform_block_size` 与两个变换层次深度。第七组的取值计算出的这四个字段分别为 0、3、0、3，两个深度为 0，都是 HEVC 允许的取值，写入器按原样写。

### 码流缓冲改在 DEFAULT 目标并读回

- 改了什么：
  - `d3d12_video_encoder` 为每个在途池槽位的每一片另建一份内部 DEFAULT 码流缓冲（`m_spBitstreamShadowBuffers`），`EncodeFrame` 与 `EncodeFrame1` 的 `CompressedBitstream` 只指向它；前端交来的 READBACK 码流缓冲改为复制目标。
  - 主机写的参数集头部照旧经 `buffer_subdata` 写进这份 DEFAULT 缓冲；DEFAULT 不能直接映射的分支照旧 flush 出 `headers_upload_completion_fence`。
  - 新增一条 `D3D12_COMMAND_LIST_TYPE_COPY` 队列及其命令分配器与命令列表。编码队列执行后在 `LastSlice` 栅栏上发信号，解析队列等这个值再执行解析并发出解析完成栅栏，复制队列等解析完成栅栏后执行码流与解析结果的复制，最后在帧完成栅栏上发信号。
  - 帧完成栅栏（前端取的 `pAsyncFence`）由复制队列在复制之后发出，因此覆盖码流与解析的读回；池槽位复用、复制分配器复位与内部目标销毁都不早于这一点。
- 为什么：`EncodeFrame` 的码流资源只能位于 DEFAULT、UPLOAD、GPU_UPLOAD 或 CUSTOM 堆，CUSTOM 堆不能是 `WRITE_BACK`；本设备的 READBACK 按运行时属性映成 CUSTOM 加 `WRITE_BACK`，在 IO 不一致的视频架构上被运行时拒收。前端交来的码流模板是 `PIPE_USAGE_STAGING`（READBACK），因此驱动内部另建 DEFAULT 目标，再把内容复制回 READBACK 供前端映射。改法不按架构分支，两种 IO 架构都走 DEFAULT 加读回；`d3d12_bufmgr.cpp` 里普通 STAGING 的语义不变。
- 上游主线：`ext-src/mesa-main` 仍按 READBACK 直写码流，没有内部 DEFAULT 目标与复制。
- 电脑上（NVIDIA）的读回路径会间歇 `DXGI_ERROR_DEVICE_HUNG`，属平台限制，待开发板验证。

### 解析元数据改在 DEFAULT 解析目标并读回

- 改了什么：`d3d12_video_encoder` 为每个元数据槽位另建一份 DEFAULT 堆、初始 COMMON 的解析目标（`d3d12_video_enc.h` 与 `d3d12_video_enc.cpp` 的 `d3d12_video_encoder_prepare_output_buffers`）。`ResolveEncoderOutputMetadata` 与 `ResolveEncoderOutputMetadata1` 的输出参数只写这份目标，编码器原有的 READBACK 解析缓冲改为复制目标。解析在解析队列上执行完、缓冲衰减回 COMMON 之后，由码流读回的同一条复制列表把整份解析结果复制到这份 READBACK 缓冲（一帧一片时为 72 字节公共元数据加 24 字节子区域，共 96 字节）。帧完成栅栏仍由复制队列在复制之后发出，`get_feedback` 的栅栏等待与随后的映射都在这之后；解析目标按元数据槽位管理，重新创建发生在 `begin_frame` 等过该池槽位的完成栅栏之后，因此复用与销毁不早于读回完成点。
- 为什么：`ResolvedLayoutMetadata.pBuffer` 要处于 `VIDEO_ENCODE_WRITE`（调试层 ERROR 538），而 READBACK 堆只允许 COMMON、COPY_DEST 和 RESOLVE_DEST（调试层 ERROR 741）；运行时的视频架构校验另有"解析缓冲不得位于 WRITE_BACK 的自定义堆"这一条。上游把这份缓冲建在 READBACK、初始 COPY_DEST，在非 IO 一致的视频架构上不能作为解析目标。解析结果改为先写 DEFAULT 堆再复制回来，在两种 IO 架构上都成立，不按架构分支。
- 上游主线：`ext-src/mesa-main` 的 `d3d12_video_encoder_prepare_output_buffers` 仍把解析缓冲建在 READBACK、初始 COPY_DEST，解析输出直接指向它。
- 电脑上（NVIDIA）的读回路径会间歇 `DXGI_ERROR_DEVICE_HUNG`，属平台限制，待开发板验证。

### 切片、后置头部与统计输出改在 DEFAULT 目标并读回

- 改了什么：
  - 后置头部模式：`EncodeFrame` 原本直接写主机的 READBACK 暂存码流缓冲（`spStagingBitstreams`）。现在为每片另建同 `m_MaxOutputBitstreamSize` 的 DEFAULT 暂存目标（`spStagingBitstreamTargets`），`EncodeFrame` 只写它；主机的暂存缓冲改为复制目标，`get_feedback` 仍映射那份缓冲（`d3d12_video_encoder_encode_bitstream_impl`）。
  - 切片模式的大小与偏移报告：`D3D12_VIDEO_ENCODER_SUBREGION_COMPRESSED_BITSTREAM` 的大小与偏移数组原本直接指向两族 READBACK 资源（`pspSubregionSizes`、`pspSubregionOffsets`）。现在另建两族 DEFAULT 目标（`pspSubregionSizesTargets`、`pspSubregionOffsetsTargets`）交给编码器，主机侧的两族资源改为复制目标；该片编码完由该片的复制列表把两份报告复制回去，`get_slice_bitstream_data` 在这之后才映射它们。
  - 切片的低延迟：每片一条 COPY 分配器与命令列表，按池槽位按需补齐（`d3d12_video_encoder_ensure_slice_copy_objects`）。`flush` 让每片的复制列表先等该片的编码通知栅栏（`ppSubregionFences`）再执行，执行完发出该片的读回完成栅栏（`pspSliceCopyDoneFences`），并把它作为 `slice_fences[i]` 交给前端。自动切片布局（`D3D12_VIDEO_ENCODER_FRAME_SUBREGION_LAYOUT_MODE_AUTO`）下驱动器不保证为每一片都通知，逐片等待会永不返回，因此这一布局改为等最后一片的编码栅栏，各片的复制依次执行。
  - 帧 PSNR：前端交来的 PSNR 缓冲是 READBACK，解析不能直接写它。现在为每个元数据槽位另建一份 DEFAULT 目标（`m_spFramePsnrTarget`，大小取前端缓冲的宽度），`ResolveEncoderOutputMetadata1` 的 `ResolvedFramePSNRData` 只指向它；解析完由复制列表把字节复制到前端那份缓冲，前端仍按原缓冲取用。
  - 资源生命周期：各片复制列表的分配器与其他复制分配器一样在池槽位的完成栅栏之后复位（`d3d12_video_encoder_sync_completion`）；帧完成栅栏由复制队列在全部复制之后发出，资源复用与销毁都以它为准，`pAsyncFence` 覆盖最后一次读回。
- 为什么：非 IO 一致的视频架构上，编码与解析的输出资源都不能落在 WRITE_BACK 的自定义堆（READBACK 在本设备的堆属性），后置头部码流、切片的大小与偏移报告和帧 PSNR 都是编码或解析的输出。改法不按架构分支，两种 IO 架构都走 DEFAULT 加读回。
- 统计中不改的三项：QP、SATD 与比特分配三种统计由前端 `stats_buffer_manager::CreateSample` 建成 `D3D12_HEAP_TYPE_DEFAULT` 纹理，GPU 直接写，应用按 D3D12 资源取用，不经主机读回，因此没有改动。帧 PSNR 的前端缓冲是 `PIPE_USAGE_STAGING`，应用要映射它，读回就放在驱动侧的复制列表上，`frontends/mediafoundation/encode.cpp` 不改。
- 没有关闭的分支：进入编码或解析输出的可选输出已全部改为 DEFAULT 加读回，没有需要经能力回答报告不支持的统计或切片分支。关闭切片要在 `d3d12_video_screen.cpp` 的 `get_sliced_encode_support` 改能力回答，不在本项改动的范围内。
- 上游主线：`ext-src/mesa-main` 的 `spStagingBitstreams`、`pspSubregionSizes`/`pspSubregionOffsets` 与 `ResolvedFramePSNRData` 仍直接指向 READBACK 资源，没有复制。
- 电脑上（NVIDIA）与前面的读回路径一样会间歇 `DXGI_ERROR_DEVICE_HUNG`，属平台限制，待开发板验证。本驱动只报一帧一片，切片与后置头部两条路径在开发板上不走到，只做代码核对。

### 输出类型没有码率时按分辨率与帧率推缺省值

- 改了什么：`OnOutputTypeChanged`（`mftransform.cpp` 的 `// Handle MF_MT_AVG_BITRATE` 一段）读 `MF_MT_AVG_BITRATE` 之后，取不到该属性、或取到 0 时按这一个输出类型的帧大小与帧率推一个目标码率填进 `m_uiOutputBitrate`，推法调码率控制库头里的 `venc_rc_default_bps`（`venc_rc.h` 的 `static inline`）。推出非 0 时写一行 `MFE_INFO`，一行里带参与推算的字段与值：宽、高、帧率分子分母、推出来的码率、下限 `VENC_RC_BPS_MIN`；推不出（宽高或帧率超出码率配置的取值范围）时另写一行 `MFE_ERROR`，同样带这四个字段与宽高、帧率分母、下限三个取值，`m_uiOutputBitrate` 仍留 0。
- 为什么：0 的 CBR 目标码率一路传到驱动后被 `VENC_RC_BPS_MIN`（1000 bit/s）拒收（判据是 `venc_rc.c` 的 `venc_rc_check_config` 对 `target_bps` 的取值范围核对，下限是 `venc_rc.h` 的 `VENC_RC_BPS_MIN`），编码器因此建不起来，录屏切片看到的是 `REC-HWTRY result=rejected` 与驱动的一条 `invalid argument`。微软的文档写明 H.264 编码器的输出类型上 `MF_MT_AVG_BITRATE` 必须大于 0 [参考: ext-src/ms-win32-medfound/desktop-src/medfound/h-264-video-encoder.md:51]，即调用方本该给；缺了时前端要自己补一个合理的缺省值，而不是把 0 交给驱动。
- 推法：每像素每帧 1/8 位，即 `宽 × 高 × 帧率分子 / (8 × 帧率分母)`，先乘后除、只截断一次（分数帧率按精确值）；取值截到 `VENC_RC_BPS_MIN`～`VENC_RC_BPS_MAX`。1080p30 得 7,776,000 bit/s，1280×720 30 帧得 3,456,000，1920×1080 的 30000/1001 得 7,768,231。系数照厂商库 MPP 的编码工具未给码率时的取法 [参考: ext-src/rockchip-mpp/utils/mpi_enc_utils.c:2227-2228]，上下限的理由与逐条算式见[码率控制的设计](../rate-control/design.md) 的"缺省码率"一节；两者只差分数帧率的换算（MPP 先把帧率截成整数）。
- 四种码率模式都取这一个值：CBR、峰值受限 VBR、不受限 VBR 与质量档的 QVBR 在 `encode_h264.cpp`/`encode_hevc.cpp` 里都用 `m_uiOutputBitrate`（`CODECAPI_AVEncCommonMeanBitRate` 设过时以它为准，与微软文档里"两个都设时 CODECAPI 覆盖"的规则一致）。因此在读属性的这一处补，不在各模式的分支里补，也与调用方设 CODECAPI 的先后无关。
- 上游主线：`ext-src/mesa-main` 的 `OnOutputTypeChanged` 仍把取不到的 0 留着 [参考: ext-src/mesa-main/src/gallium/frontends/mediafoundation/mftransform.cpp:469-471]，没有推缺省值。
- 单测：推法本身由 `venc_rc_test.c` 的 `test_default_bps` 在主机上核（用例 `rkvenc_rc`）。HMFT 一侧没有主机单测：`mediafoundation/test` 的 gtest 要真实的 D3D12 视频编码设备，WARP 不支持视频编码；本项对 `mftransform.cpp` 只核单文件编译 0 警告，回归以上板切片为准。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 关闭 d3d12 的图形管线，只编视频 | 前端只要求 d3d12 的视频；关图形不链 DXIL 编译器、运行时不找 `DXIL.dll` | 照上游 CI 打开图形、编全部驱动与编码 | 根 `meson.build` 的 `_mediafoundation_drivers`；`drivers/d3d12/meson.build` 的 `libd3d12_deps` |
| 只编 h264enc 与 h265enc | VEPU580 不编 AV1；多编一种编码多一份 DLL 与一套注册 | 三种编码都编 | `mesa/build.ps1` 的 `-Hmft` 参数组 |
| 用 MSVC，构建类型与 CRT 照上游 CI（`release`、`b_vscrt=mt`） | 上游前端依赖 MSVC 把联合体的 `= {}` 整体清零；clang-cl 只清零第一个成员，HEVC 写 SPS 时读到不定值、`assert` 失败。用上游 CI 的工具链不需要改上游源码 | 用其余 mesa 档的 clang-cl 交叉工具链（HEVC 编码中止）；clang-cl 加上游源码补丁（本项目没有为这处读数改上游源码） | 上游 `.gitlab-ci/windows/mesa_build.ps1`；`frontends/mediafoundation/context.h` 的 `DX12EncodeContext`；`cross/win-x64-msvc.ini`、`cross/aarch64-msvc.txt` |
| 关闭 `assert`（`b_ndebug=true`），不照上游 CI 的 `false` | MFT 由应用进程装载；上游的错误路径先把结果置为失败再返回，`assert` 只会把这次失败变成模态消息框并中止应用进程 | 照上游 CI 保留 `assert` | `drivers/d3d12/d3d12_video_enc.cpp` 的 `d3d12_video_encoder_get_feedback`；根 `meson.build` 的 `/we4189` 与 `b_ndebug` 一段 |
| 另立 `-Hmft` 档，不在主档加选项 | 主档带 PanVK 与 `HAVE_LIBDRM`；MFT 的参数组与主档没有共同项 | 在主档上加几个选项 | `mesa/build.ps1` 的 `.DESCRIPTION` |
| 产物进 `mesa/out/<时间>-hmft/<arch>/` 并写 `source.txt` | `mesa/out` 由各次构建共用，打包要按提交核对产物 | 只留在构建目录 | `mesa/build.ps1` 的 `-D3d12` 档产物段 |
