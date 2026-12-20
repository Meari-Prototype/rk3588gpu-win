# WebGPU 的外部规则：Chromium 与 Dawn 怎样选适配器

本文件写 Edge 的 GPU 进程为 WebGPU 选适配器的判定次序、Dawn 的 D3D12 后端建物理设备时的硬性要求与本驱动对每一项的回答，以及开发板上 Edge 的进程与日志的行为。对驱动的要求汇总见 [design.md](design.md)，取证的方法与验证记录见 [testing.md](testing.md)，现象与处理见 [troubleshooting.md](troubleshooting.md)。

- Chromium：Edge 的浏览器内核。下文的 Chromium 源码与 Dawn 源码是同一时期的上游版本，Edge 158 的行为按此推定。
- SwiftShader：Chromium 自带的 CPU 实现的 Vulkan 驱动。页面结果行里的 `google/swiftshader/SwiftShader Device (LLVM 10.0.0)` 就是它。

## Chromium 的 GPU 进程怎样取适配器

页面调用 `requestAdapter()` 后，GPU 进程的 `WebGPUDecoderImpl` 按下面的次序取适配器。前一步决定了结果时，后面的步骤不再执行。

1. WebGPU 的特性状态是"软件"（`kGpuFeatureStatusSoftware`）且没有指定 OpenGLES 后端时，GPU 进程强制取回退适配器，D3D12 一步整个跳过，本驱动的 D3D12 适配器不会被打开 `[参考: ext-src\google-dawn-adapter\chromium\gpu\command_buffer\service\webgpu_decoder_impl.cc:1257-1267]`。
2. 回退适配器（SwiftShader）只在启动时加了 `--enable-unsafe-webgpu` 时允许；不允许而又要强制回退时，返回空适配器 `[参考: ext-src\google-dawn-adapter\chromium\gpu\command_buffer\service\webgpu_decoder_impl.cc:1685-1691]`。
3. 不强制回退时，Windows 上先取 ANGLE 的 D3D11 设备所在适配器的 LUID，只请求这一台；取不到时写一行 `Failed to query ID3D11Device from ANGLE.` 并返回空适配器 `[参考: ext-src\google-dawn-adapter\chromium\gpu\command_buffer\service\webgpu_decoder_impl.cc:1752-1763]`。
4. `--use-webgpu-adapter` 未给时，Windows 上只找 D3D12 后端 `[参考: ext-src\google-dawn-adapter\chromium\gpu\command_buffer\service\webgpu_decoder_impl.cc:1780-1811]`。这个开关只认 `d3d11`、`opengles`、`swiftshader` 与缺省四种取值，没有单独选 D3D12 的取值 `[参考: ext-src\google-dawn-adapter\chromium\gpu\config\gpu_preferences.h:42-47]`。
5. Dawn 返回的每一台适配器都要通过三项检查才被采用 `[参考: ext-src\google-dawn-adapter\chromium\gpu\command_buffer\service\webgpu_decoder_impl.cc:1816-1877]`：
   - 厂商名单：只在没有 `--enable-unsafe-webgpu` 时检查 `[参考: ext-src\google-dawn-adapter\chromium\gpu\command_buffer\service\webgpu_decoder_impl.cc:1672-1678]`。Windows 的 D3D12 后端只放行 AMD、Intel、微软、NVIDIA 与（另有特性开关时的）Qualcomm，其余厂商记 `WindowsLimitedSupport` `[参考: ext-src\google-dawn-d3d12\chromium\gpu\config\webgpu_blocklist_impl.cc:73-101]`。
   - 能导入外部纹理，或是 SwiftShader。判定函数 `WebGPUAdapterSupportsExternalTextures` 的源码本机没有；Dawn 的 D3D12 物理设备对外部图像固定回答支持 `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\PhysicalDeviceD3D12.cpp:72-75]`，因此推定这一项对本适配器成立 `[推断]`。
   - 强制的功耗偏好：只在 `--use-webgpu-power-preference` 强制取集成或独立显卡时检查。
6. D3D12 一步没有取到可用的适配器、且允许回退时，改用 Vulkan 后端并设 `forceFallbackAdapter`，取到的就是 SwiftShader `[参考: ext-src\google-dawn-adapter\chromium\gpu\command_buffer\service\webgpu_decoder_impl.cc:1894-1910]`。

因此，页面结果是 SwiftShader 有三种可能：第 1 步强制回退；第 3、4 步请求的 D3D12 适配器在 Dawn 里建物理设备失败；或第 5 步的检查不通过。只有第二种会让本驱动的 D3D12 用户态驱动看到 `OpenAdapter12`。

## Dawn 的 D3D12 后端怎样建物理设备

- 带 LUID 请求时，Dawn 只为这个 LUID 建一台物理设备 `[参考: ext-src\google-dawn-adapter\src\dawn\native\d3d\BackendD3D.cpp:143-152]`。建的过程出错时，错误经 `ConsumedErrorAndWarnOnce` 写成一条警告，这台适配器被丢弃，不中止请求 `[参考: ext-src\google-dawn-adapter\src\dawn\native\d3d\BackendD3D.cpp:146-150]`。
- 下表是建物理设备时的硬性步骤，任一步失败即丢弃这台适配器。"本驱动的回答"取自开发板实测：Edge 的进程在 `RK_D3D12=1`、`RK_D3D12_LEVEL=11_0` 下打开本适配器、建成设备时的驱动日志。

| 步骤 | 要求 | 依据 | 本驱动的回答 |
|---|---|---|---|
| 建设备 | `D3D12CreateDevice(适配器, D3D_FEATURE_LEVEL_11_0)` 成功，即功能等级不低于 11_0 | `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\BackendD3D12.cpp:83-89]`、`[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\PhysicalDeviceD3D12.cpp:102-107]` | D3D12 开关关闭时 `OpenAdapter12` 拒绝，建设备失败。开关打开后，功能等级按[功能等级的逐项判定](../../loading/feature-level-11-1/README.md)定出，`RK_D3D12_LEVEL` 只向下截断。设 `RK_D3D12_LEVEL=11_0` 时 1074 回 `11_0`，设备建成（开发板实测） |
| 厂商拦截 | 不是 Intel 第 7 代核显 | `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\PhysicalDeviceD3D12.cpp:1018-1029]` | 不涉及 |
| 架构查询 | `CheckFeatureSupport(D3D12_FEATURE_ARCHITECTURE)` 成功 | `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\D3D12Info.cpp:81-84]` | 1002 回 `UMA=TRUE`，满足（开发板实测） |
| 选项查询 | `CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS)` 成功 | `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\D3D12Info.cpp:89-92]` | 1006 回 124 字节，满足（开发板实测） |
| 着色器模型 | 最高着色器模型不低于 5.1 | `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\D3D12Info.cpp:179-198]` | 1012 回 5.1 与 6.0～6.8，满足（开发板实测） |
| 功能等级与绑定层级 | 最高功能等级是 11_0 时资源绑定层级不低于 2 | `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\PhysicalDeviceD3D12.cpp:298-313]` | 1006 回 `ResourceBindingTier=2`（层级 3 要 11_1），满足（开发板实测） |

- 开关与等级都满足时，上表没有一项不满足。D3D12 开关有环境变量 `RK_D3D12` 与文件 `C:\rock5t\rk_d3d12_on.txt` 两种来源（`d3d12_policy.cpp` 的 `d3d12_policy_gate`）；进程看不到其中任何一处时 `OpenAdapter12` 拒绝，第一行不满足，Dawn 丢弃本适配器。功能等级由驱动逐项判定，不依赖环境变量；环境变量 `RK_D3D12_LEVEL` 只作上限（`d3d12_adapter.c` 的 `OpenAdapter12` 调 `d3d12_caps_level_decide`）。
- Dawn 按 UMA 把本适配器记为集成显卡（`IntegratedGPU`）`[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\PhysicalDeviceD3D12.cpp:116-120]`；带 `DXGI_ADAPTER_FLAG_SOFTWARE` 的适配器记为 CPU `[参考: ext-src\google-dawn-adapter\src\dawn\native\d3d\PhysicalDeviceD3D.cpp:100-105]`。
- Dawn 丢弃适配器时的原因文字交给实例的日志回调；创建实例时没有给回调的，用 Dawn 自带的日志输出 `[参考: ext-src\google-dawn-adapter\src\dawn\native\Instance.cpp:131-152]`、`[参考: ext-src\google-dawn-adapter\src\dawn\native\Instance.cpp:401-404]`。这条路径不经 Chromium 的 `--v` 与 `--vmodule`。Chromium 为 WebGPU 建 Dawn 实例时不带日志回调（`CreateForWebGPU` 传入的 Dawn 实例描述为空，`Create` 只设开关、搜索路径与平台）`[参考: ext-src\chromium-gpu-sandbox\dawn_instance.cc:57-66]`、`[参考: ext-src\chromium-gpu-sandbox\dawn_instance.cc:157-168]`，Dawn 因此用缺省回调，警告与错误写到标准错误 `[参考: ext-src\google-dawn-adapter\src\dawn\native\Instance.cpp:400-404]`、`[参考: ext-src\google-dawn-adapter-2\src\utils\log.cc:115-119]`；官方构建在沙箱进程里取不到标准句柄时整条丢弃 `[参考: ext-src\google-dawn-adapter-2\src\utils\log.cc:121-132]`。Dawn 丢弃本适配器的原因文字因此在开发板上取不到。

## 开发板上 Edge 的进程与日志

- 启用 GPU 沙箱的 Edge GPU 进程不写 `C:\rock5t\tmp` 下的用户态驱动日志（开发板实测：该进程既没有 `d3d10umd-<进程号>.log`，也没有 `d3d12umd-<进程号>.log`）。两个用户态驱动的日志文件第一次打开失败时，各经 `OutputDebugStringA` 写一行路径与 `GetLastError`（`d3d12umd: cannot open the log file …`、`d3d10umd: cannot open the log file …`），之后不再重试；D3D12 的关键行与错误行改经 `OutputDebugStringA` 输出（`d3d12_log.c`），D3D10/11 的各行本来就同时写到 `OutputDebugStringA`（`Debug.cpp`）。因此，没有 D3D12 日志不能说明 GPU 进程没有打开本适配器；调试输出里有 `d3d12umd: cannot open the log file` 一行，说明该进程装载了本驱动并写过日志。
- 开发板实测，同一次开机、同一参数、只差 `--disable-gpu-sandbox` 的两次运行（脚本只设环境变量，没有文件开关）：
  - 带沙箱（`edge://gpu` 的 `Sandboxed: true`）：页面结果是 SwiftShader；为页面取适配器的 GPU 进程没有驱动日志。Dawn Info 一节列 `D3D11 backend - RK3588 Mali-G610 GPU`（两项）、`D3D12 backend - Microsoft Basic Render Driver`、`Vulkan backend - SwiftShader Device (LLVM 10.0.0)`、`D3D11 backend - Microsoft Basic Render Driver`。沙箱里 Dawn 的 D3D12 后端本身可用（在 Microsoft Basic Render Driver 上建成了），缺的只是本适配器的 D3D12 一项；Vulkan 后端只有 SwiftShader。
  - 不带沙箱（`Sandboxed: false`）：页面结果是 `adapter=RK3588 Mali-G610 GPU`。Dawn Info 除上述各项外另列 `D3D12 backend - RK3588 Mali-G610 GPU`（两项）与 `Vulkan backend - Mali-G610 MC4`（两项，即本项目的 Vulkan 驱动）。为页面取适配器的 GPU 进程写 `OpenAdapter12: ACCEPT process msedge.exe (d3d12 on: env)`。
  - 不带沙箱时这个进程建成三台 D3D12 设备，分两个时刻：第一台在 16:39:25.601，页面结果（16:39:27.577）之前，是 Dawn 为页面建的那台 `[推断]`（依据只是时刻先后）；另两台在 16:40:15.385 与 16:40:15.856，页面结果约 48 秒之后，分别约 1.2 秒与 0.7 秒后销毁，调用方未查明。
  - 两次的 `GL_RENDERER` 都是本适配器上的 ANGLE D3D11 设备，WebGPU 一行都是 `Hardware accelerated`。因此"强制回退"与"ANGLE 不在本适配器上"两种可能已排除。带沙箱时少了本适配器的两项：D3D12 后端与 Vulkan 后端；本适配器的 D3D11 一项两次都在。
- 带沙箱那一次的 `chrome_debug.log` 有一行 `D3D12CreateDevice failed: 指定的设备接口或功能级别在此系统上不受支持。 (0x887A0004)`（开发板实测）。写这一行的是为页面取适配器的 GPU 进程，源位置 `media\gpu\windows\d3d12_helpers.cc`，下一行是 `media\gpu\gpu_video_encode_accelerator_factory.cc` 的 `Failed to create D3D12 device`，即 Chromium 视频编码一侧建 D3D12 设备时写出；时刻 16:34:17.367，在页面结果（16:33:34.036）之后 43 秒。这一行不写适配器。它是在本适配器上返回的，以及 Dawn 为页面建设备时得到同样的返回值，两者都是 `[推断]`。
- 运行时在功能等级不够时返回 `0x887A0004`，不调用 `pfnCreateDevice`（[运行时对适配器的调用](../../loading/adapter/platform.md)，开发板实测）。`OpenAdapter12` 返回 `E_FAIL`（放行门拒绝）、或运行时装不上本驱动时 `D3D12CreateDevice` 返回什么，开发板上没有测过，公开文档也未写（见[下节](#带沙箱时缺少本适配器的可能原因)末表的最后一行）。
- 每次启动 Edge 数十秒到约两分钟后，另有一个 `gpu-process` 类型的 Edge 进程启动并自行退出（开发板实测：`chrome_debug.log` 里该进程号的第一行是 `No entry found for gpu-process/global`，启动后约 46 秒、49 秒与约 123 秒各出现过）。带沙箱与不带沙箱时都有这个进程。它能写用户态驱动日志，能看到 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`（日志 `OpenAdapter12: ACCEPT process msedge.exe (d3d12 on: env)` 与 `caps level=11_0`），因此它不在 GPU 沙箱里。`edge://gpu` 的 `Driver D3D12 feature level: D3D 11.0` 在带沙箱时仍然显示，来自这个进程 `[推断]`。它的行为与 Chromium 不带沙箱的 GPU 信息收集进程一致 `[推断]`，本机没有 Chromium 对应部分的源码。
- 这个进程通常打开本 D3D12 适配器五次：前四次只查询后关闭，第五次建设备，建一个空根签名、一个只有顶点着色器的图形管线和一个计算管线，然后正常销毁（`pfnDestroyDevice` 时没有未释放的对象，没有拒绝行）。有时它不打开 D3D12（开发板实测：同一页面、同一参数、同一用户数据目录的两次运行各出现一种）。它在页面写出结果之后才运行，与页面取到哪台适配器无关。
- 页面结果之前启动的 `gpu-process` 进程才是为页面取适配器的 GPU 进程。

### 带沙箱时缺少本适配器的可能原因

结论：Chromium 的 GPU 进程在降权（`LowerToken`）的最后一步给自己打开"只装载微软签名的映像"这一进程缓解策略。ANGLE 的 D3D11 设备在降权之前建好，D3D11 用户态驱动那时已经装进进程；Dawn 为页面建 D3D12 设备与 Vulkan 实例在降权之后，D3D12 运行时要装的 `rk3588gpu_umd12.dll` 与 Vulkan 加载器要装的 `vulkan_panfrost.dll` 只有本项目的测试签名，映射时被系统拒绝。这一结论的依据是 Chromium 与 Dawn 的源码和微软文档，与开发板上的全部现象相符。其中两点尚未在开发板上直接读到：开发板上的 Edge 158 是否照上游给 GPU 进程打开这一策略；开发板开着测试签名模式，测试签名的映像是否同样被拒。读法与判读表见 [testing.md](testing.md)"开发板判据"一节。

#### 依据

| 步 | 事实 | 依据 |
|---|---|---|
| 1 | 所有沙箱进程的启动后缓解都含 `MITIGATION_FORCE_MS_SIGNED_BINS`。不加的情形只有两种：命令行带 `--allow-third-party-modules`；进程类型是屏幕 AI、语音识别、Media Foundation CDM 或平台运行时。GPU 进程不在这四类里 | `[参考: ext-src\chromium-gpu-sandbox\sandbox_win.cc:501-510]`、`[参考: ext-src\chromium-gpu-sandbox\sandbox_win.cc:525-528]` |
| 2 | GPU 进程的委托不用缺省策略，另设：初始令牌 `USER_RESTRICTED_SAME_ACCESS`，降权后 `USER_LIMITED`；作业级别 `kLimitedUser`；完整性级别低（在 winlogon 桌面上时推迟到降权时再降）。"不用缺省策略"只跳过缺省的令牌与完整性设置，不影响第 1 步的启动后缓解 | `[参考: ext-src\chromium-gpu-sandbox-2\content\browser\gpu\gpu_process_host.cc:403-455]`、`[参考: ext-src\chromium-gpu-sandbox\sandbox_win.cc:553-558]` |
| 3 | 这个标志的含义是"阻止装载非微软签名的映像"；作为启动后缓解，它被设成 `ProcessSignaturePolicy` 的 `MicrosoftSignedOnly` 位，没有设允许 WHQL 签名的那一位 | `[参考: ext-src\chromium-gpu-sandbox-2\sandbox\win\src\security_level.h:236-239]`、`[参考: ext-src\chromium-gpu-sandbox-2\sandbox\win\src\process_mitigations.cc:255-268]` |
| 4 | 启动后缓解在 `LowerToken` 的最后一步打开 | `[参考: ext-src\chromium-gpu-sandbox-2\sandbox\win\src\target_services.cc:127-155]`、`[参考: ext-src\chromium-gpu-sandbox-2\sandbox\win\src\process_mitigations.cc:341-347]` |
| 5 | Windows 上 GPU 进程先初始化 ANGLE（`InitializeGLNoExtensionsOneOff`，建 D3D11 设备），在 `InitializeAndStartSandbox` 的后段才调 `EnsureSandboxInitialized`，后者调 `LowerToken`。"提前启动沙箱"在 Windows 上只表示提前做降权前的准备，提前降权只在 Linux 与 ChromeOS 上 | `[参考: ext-src\chromium-gpu-sandbox-2\gpu\ipc\service\gpu_init.cc:504-522]`、`[参考: ext-src\chromium-gpu-sandbox-2\gpu\ipc\service\gpu_init.cc:541-550]`、`[参考: ext-src\chromium-gpu-sandbox-2\gpu\ipc\service\gpu_init.cc:574-584]`、`[参考: ext-src\chromium-gpu-sandbox-2\gpu\ipc\service\gpu_init.cc:970-973]`、`[参考: ext-src\chromium-gpu-sandbox\gpu_main.cc:710-731]` |
| 6 | Chromium 的注释写明后果：这一策略下降权之后再装非微软签名的 DLL 会失败；为避免这一结果，在降权之前预装 SwiftShader（条件满足时）与 DXC。没有为系统的 D3D12 或 Vulkan 用户态驱动预装 | `[参考: ext-src\chromium-gpu-sandbox-2\gpu\ipc\service\gpu_init.cc:726-757]` |
| 7 | 页面的 `requestAdapter` 由初始化之后才建的 GPU 子线程处理；`CreatePreferredAdapter` 调 Dawn 的 `EnumerateAdapters`，Dawn 这时才为本适配器调 `D3D12CreateDevice`（`d3d12.dll` 从系统目录装） | `[参考: ext-src\chromium-gpu-sandbox\gpu_main.cc:411-412]`、`[参考: ext-src\chromium-gpu-sandbox\gpu_main.cc:463-466]`、`[参考: ext-src\google-dawn-adapter\chromium\gpu\command_buffer\service\webgpu_decoder_impl.cc:1680]`、`[参考: ext-src\google-dawn-adapter\chromium\gpu\command_buffer\service\webgpu_decoder_impl.cc:1878-1883]`、`[参考: ext-src\google-dawn-vulkan\src\dawn\native\d3d12\PlatformFunctionsD3D12.cpp:65-66]`、`[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\BackendD3D12.cpp:83-89]` |
| 8 | Dawn 的 Vulkan 后端在 Windows 上依次试 SwiftShader（`vk_swiftshader.dll`）与系统的 Vulkan 加载器（`vulkan-1.dll`）。两者都按搜索路径找：先找 Chromium 给的模块目录，再找 Dawn 所在目录与程序目录，最后按缺省目录找。建实例失败只记一条警告，跳过这一项 | `[参考: ext-src\google-dawn-vulkan\src\dawn\native\vulkan\BackendVk.cpp:145-156]`、`[参考: ext-src\google-dawn-vulkan\src\dawn\native\vulkan\BackendVk.cpp:316-333]`、`[参考: ext-src\google-dawn-vulkan\src\dawn\native\vulkan\BackendVk.cpp:557-566]`、`[参考: ext-src\google-dawn-vulkan\src\dawn\common\DynamicLib.cpp:83-102]`、`[参考: ext-src\google-dawn-vulkan\src\dawn\common\DynamicLib.cpp:142-152]`、`[参考: ext-src\google-dawn-adapter\src\dawn\native\Instance.cpp:392-394]`、`[参考: ext-src\google-dawn-adapter\src\dawn\native\Instance.cpp:406-415]`、`[参考: ext-src\chromium-gpu-sandbox\dawn_instance.cc:138-168]` |
| 9 | `MicrosoftSignedOnly` 使进程不装载非微软签名的映像 `[参考: ext-src\ms-learn-process-signature\process_mitigation_binary_signature_policy.html:822]`。Code integrity guard 由内存管理器在映射映像时拦截，返回 `STATUS_INVALID_IMAGE_HASH` `[参考: ext-src\ms-learn-process-signature\exploit-protection-reference.html:951]`；这个状态码与 Win32 错误码 577 `ERROR_INVALID_IMAGE_HASH` 的消息文字相同 `[SDK: ntstatus.h:9245-9251]`、`[SDK: winerror.h:4326-4332]`，`LoadLibraryExW` 失败时报 577 `[推断]`。被拒时代码完整性日志写事件 3033 `[参考: ext-src\ms-learn-process-signature\event-id-explanations.html:779]` | 见左列 |
| 10 | 本驱动包只做测试签名。D3D11 与 D3D12 的用户态驱动是两个文件：`UserModeDriverName` 前三项是 `rk3588gpu_umd.dll`，第四项是 `rk3588gpu_umd12.dll`；Vulkan 驱动是 `VulkanDriverName` 清单同目录的 `vulkan_panfrost.dll` | [签名](../../../install/package/signing/README.md)；`driver/rk3588gpu.inf` 的 `UserModeDriverName` 与 `VulkanDriverName` 两行 |

#### 对开发板现象的解释

| 现象（开发板实测） | 解释 |
|---|---|
| 本适配器的 D3D11 一项在；为页面取适配器的进程写了 `OpenAdapter10_2: ACCEPT` | ANGLE 在降权之前建 D3D11 设备，`rk3588gpu_umd.dll` 与它的实体那时已经装进进程。Dawn 的 D3D11 后端之后再建设备，运行时用已装入的同一模块，不再映射文件 `[推断]` |
| 本适配器的 D3D12 一项缺；同一进程没有 `OpenAdapter12` 行、`d3d12umd: cannot open the log file` 行与 `RKSHIM` 行 | D3D12 运行时映射垫片 `rk3588gpu_umd12.dll` 时被拒，垫片的代码一行都没有运行，垫片与实体都写不出任何行 |
| `D3D12 backend - Microsoft Basic Render Driver` 在 | WARP 是系统组件，带微软签名 `[推断]` |
| 本适配器的 Vulkan 一项缺，`Vulkan backend - SwiftShader Device (LLVM 10.0.0)` 在 | 与 D3D12 同因：Dawn 在沙箱里照样试系统的 Vulkan 加载器，不是 Chromium 不启用它；加载器装 `vulkan_panfrost.dll` 时被拒 `[推断]`。Edge 安装目录自带的 `vulkan-1.dll` 与 `vk_swiftshader.dll` 由 Microsoft Corporation 签名，在这一策略下正常映射（电脑实测，见下文） |
| 加 `--disable-gpu-sandbox` 后三项都在 | 这个开关使 GPU 进程的沙箱类型为无沙箱 `[参考: ext-src\chromium-gpu-sandbox-2\content\browser\gpu\gpu_process_host.cc:479-485]`，不建沙箱配置，也就没有这一策略 |
| 同一进程的 `chrome_debug.log` 有 `D3D12CreateDevice failed: … (0x887A0004)` | 视频编码一侧在降权之后为本适配器建 D3D12 设备，同样装不上用户态驱动 `[推断]`。运行时装不上用户态驱动时 `D3D12CreateDevice` 返回什么，公开文档未写，未查到：查过 `D3D12CreateDevice` 的参考页 `[参考: ext-src\ms-sdk-api-d3d12\sdk-api-src\content\d3d12\nf-d3d12-d3d12createdevice.md:90-99]`、Direct3D 12 返回值页 `[参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\d3d12-graphics-reference-returnvalues.md:15-26]` 与 `DXGI_ERROR` 页（只写 `DXGI_ERROR_UNSUPPORTED` 表示设备或驱动不支持所请求的功能 `[参考: ext-src\ms-learn-process-signature\dxgi-error.html:838-839]`），搜索过 `DXGI_ERROR_UNSUPPORTED`、`0x887A0004`、`user-mode driver`、`UMD` |

#### 电脑上的对照

电脑（Windows 11 26100，Edge 158.0.4370.45，与开发板的 Edge 同版本）上用判据切片的同一段脚本在 `pwsh` 里取得以下读数（电脑实测）：

- 打开 `MicrosoftSignedOnly` 后读回 `ProcessSignaturePolicy` 的标志为 `0x5`，即 `MicrosoftSignedOnly` 与 `MitigationOptIn` 两位 `[SDK: winnt.h:13136-13148]`；不开时为 `0x0`。
- 策略下映射成功：系统目录的 `d3d12.dll`；Edge 安装目录的 `vulkan-1.dll` 与 `vk_swiftshader.dll`（签名者 Microsoft Corporation）；Intel 与 NVIDIA 的用户态驱动，包括 Intel 单独的 D3D12 用户态驱动 `igd12umd64.dll`（签名者 Microsoft Windows Hardware Compatibility Publisher，即 WHQL 签名）。
- 策略下映射失败：系统目录的 `vulkan-1.dll`（签名者 LunarG），错误码 577。代码完整性日志写 3033：`FileNameBuffer=…\Windows\System32\vulkan-1.dll`、`ProcessNameBuffer=…\pwsh.exe`、`RequestedPolicy=8`、`ValidatedPolicy=1`、`Status=3221226536`（即 `0xC0000428`，`STATUS_INVALID_IMAGE_HASH`）；同时写 3089（被拒文件的签名信息）与缓解日志 `Microsoft-Windows-Security-Mitigations/KernelMode` 的事件 12。8 与 1 分别等于 `SE_SIGNING_LEVEL_MICROSOFT` 与 `SE_SIGNING_LEVEL_UNSIGNED` `[SDK: winnt.h:12637]`、`[SDK: winnt.h:12646]`，两个字段按签名级别解读是 `[推断]`。
- 电脑的代码完整性日志里有一条 `msedge.exe` 的 3033：`RequestedPolicy=8`，被拒的是一个第三方签名的注入 DLL。说明这一版 Edge 有进程在这一策略下运行；是哪类进程没有读到（同一时刻的缓解日志已不在）。

#### 已排除的方向

- 沙箱里的进程看不到环境变量 `RK_D3D12`、放行门因此拒绝：开发板实测排除。带沙箱运行、文件开关在（`icacls` 读回 `BUILTIN\Users:(R)` 与 `ALL APPLICATION PACKAGES:(R)`）、会话 1 与会话 0 各开一份 `dbgviewcli --accepteula` 时，为页面取适配器的 GPU 进程写了 D3D11 用户态驱动的 `OpenAdapter10_2: ACCEPT process msedge.exe (default)` 与 `d3d10umd: cannot open the log file … GetLastError=5`，同一进程没有任何 `OpenAdapter12` 行、`d3d12umd: cannot open the log file` 行与 `RKSHIM` 行。放行门运行过就会写 `REFUSE … (d3d12 off)` 或 `ACCEPT … (d3d12 on: file)`；垫片装不上实体时会写 `RKSHIM` 行。同一次开机里不带沙箱运行时页面取到本适配器，该进程写 `OpenAdapter12: ACCEPT process msedge.exe (d3d12 on: env)`。
- 驱动自身的差别：三个注册名都是 ARM64X 垫片，都按垫片所在的驱动库目录的全路径以 `LoadLibraryExW(LOAD_WITH_ALTERED_SEARCH_PATH)` 装载实体（`umdfwd\shimcore.h` 的 `rk_load_entity`）；三个 ARM64 实体的导入表相同，都只导入 `KERNEL32`、`USER32`、`GDI32`、`ADVAPI32` 与通用 C 运行库的 `api-ms-win-crt-*`，D3D12 实体多一个 `api-ms-win-crt-locale-l1-1-0.dll`（电脑上用 `dumpbin /dependents` 读构建产物）。D3D12 的放行门与 D3D11 共用同一组开关文件的读法（`d3d12_policy.cpp` 引 `UmdPolicy.h`）。D3D12 与 Vulkan 共有的 PanVK 代码在 D3D12 一侧从 `pfnCreateDevice` 才开始运行（`d3d12_device.c` 的 `d3d12_device_build_panvk`）。垫片没有运行，这些差别都不涉及。
- D3D12 开关的文件来源 `C:\rock5t\rk_d3d12_on.txt` 不经环境变量，供浏览器一类不能逐进程设置环境变量的进程使用（[开关与放行](../../loading/policy/README.md)）。驱动用 `GetFileAttributesA` 读它，只要求读属性的权限。开发板脚本建这个文件时给 `BUILTIN\Users`（`S-1-5-32-545`）与 `ALL APPLICATION PACKAGES`（`S-1-15-2-1`）显式授读，并把授权结果与 `icacls` 输出存进证据目录（[testing.md](testing.md)"脚本"一节）。

#### 剩下的可能与判清的读数

| 可能 | 说明 |
|---|---|
| 签名策略（上文的结论） | 开发板上的 Edge 给 GPU 进程打开了 `MicrosoftSignedOnly`，测试签名的 `rk3588gpu_umd12.dll` 与 `vulkan_panfrost.dll` 在这一策略下被拒 |
| Edge 不同于上游，或测试签名模式放行测试签名的映像 | 原因另在沙箱的令牌、作业对象或其他缓解措施里；本机参考没有指向其中某一项的依据 `[推断]`。测试签名模式对这一策略的影响，公开文档未写：查过 `PROCESS_MITIGATION_BINARY_SIGNATURE_POLICY`、Code integrity guard 与 App Control 事件号三页，搜索过 `test signing`、`testsigning`、`test-signed`，未查到 |

两者由一次上板判清：判据切片 `D12-LAYR-WGPU:sigpolicy` 在开发板上直接核对这一策略对本驱动三个文件的作用，并读出 Edge 以往被拒的记录；`r-edge-webgpu.sh` 的缺省与 `thirdparty` 两次运行给出 Edge 里的对照。判读表见 [testing.md](testing.md)"开发板判据"一节。

#### 修法

原因落在系统的映像签名策略上，驱动代码改不了这一核对。

1. 开发板验证：Edge 带 `--allow-third-party-modules` 启动。它保留 GPU 沙箱的其余部分，只撤掉这一策略；浏览器把这个开关抄给 GPU 进程 `[参考: ext-src\chromium-gpu-sandbox\sandbox_win.cc:504]`、`[参考: ext-src\chromium-gpu-sandbox-2\content\browser\gpu\gpu_process_host.cc:254-262]`、`[参考: ext-src\chromium-gpu-sandbox-2\content\browser\gpu\gpu_process_host.cc:1424-1427]`。`--disable-gpu-sandbox` 撤掉整个沙箱。`r-edge-webgpu.sh` 的第四个参数 `thirdparty` 与 `nosandbox` 分别加这两个开关。
2. 发布：降权之后才装的用户态驱动文件（`rk3588gpu_umd12*.dll`、`vulkan_panfrost*.dll`）要带微软的签名。Code integrity guard 的文档写明它包含 WHQL 签名 `[参考: ext-src\ms-learn-process-signature\exploit-protection-reference.html:950]`；`PROCESS_MITIGATION_BINARY_SIGNATURE_POLICY` 的文档把 WHQL 写在另一位 `MitigationOptIn` 下 `[参考: ext-src\ms-learn-process-signature\process_mitigation_binary_signature_policy.html:822]`、`[参考: ext-src\ms-learn-process-signature\process_mitigation_binary_signature_policy.html:826]`，两处说法不一。电脑实测，只设 `MicrosoftSignedOnly` 时系统读回的标志另带 `MitigationOptIn`，WHQL 签名的 Intel 与 NVIDIA 用户态驱动正常映射。本项目的驱动包只做测试签名、不实施正式签名（[签名](../../../install/package/signing/README.md)），是否把"带 GPU 沙箱的 Chromium 系浏览器用不上本驱动的 D3D12 与 Vulkan"列为已知限制，由维护者决定。
3. 驱动侧绕开 `[推断]`，未验证：让 D3D12 一项的注册名与 D3D11 共用降权之前已装入的 `rk3588gpu_umd.dll`，并让这个垫片在第一次被调用时同时装入 D3D12 的实体；运行时再装同一模块时不再映射文件，也就不再核对签名。要改 `driver/rk3588gpu.inf` 的 `UserModeDriverName` 与 `umdfwd/` 的垫片。代价：每个 D3D11 进程都多装一份 D3D12 实体；依赖 Chromium"先建 D3D11 设备、后降权"的次序；Vulkan 一项不受益。

## 本机参考查不到的判定

此前列出的判定，按现状分三类。

| 判定 | 现状 |
|---|---|
| GPU 沙箱的令牌、完整性级别、作业对象与进程缓解策略；沙箱里的 GPU 进程为 Dawn 启用哪些后端、是否装系统的 Vulkan 加载器 | 已查到，见[上节](#带沙箱时缺少本适配器的可能原因)的依据表 |
| Chromium 是否给 Dawn 实例设日志回调；Dawn 自带日志的去向 | 已查到，见"Dawn 的 D3D12 后端怎样建物理设备"一节的最后一条：不设回调，写到标准错误，沙箱里取不到 |
| 启用沙箱的 GPU 进程是否继承环境变量 | 沙箱的代理只在配置要求时过滤环境变量，过滤后只留 `Path`、`SystemDrive`、`SystemRoot`、`TEMP`、`TMP`、`LOCALAPPDATA` 与崩溃管道名 `[参考: ext-src\chromium-gpu-sandbox\broker_services.cc:316-337]`、`[参考: ext-src\chromium-gpu-sandbox\broker_services.cc:560-562]`；GPU 进程的委托与 `sandbox_win.cc` 都没有要求过滤 `[推断]`（两份文件里没有设这一项的调用）。文件开关已使这一问题不影响结论 |
| `WebGPUAdapterSupportsExternalTextures` 的条件 | 源码仍未取得。不带沙箱时页面取到本适配器（开发板实测），说明这一项对本适配器成立 |
| WebGPU 的特性状态何时为"软件" | 不再需要：两次运行的 WebGPU 一行都是 `Hardware accelerated`（开发板实测）。源码在 `ext-src\chromium-gpu-sandbox\gpu_util.cc`，未读 |
| 第二个 GPU 进程的启动时机与 D3D12 查询是否按用户数据目录缓存 | 与本节结论无关，未查。源码在 `ext-src\google-dawn-adapter-2\chromium\content\browser\gpu\gpu_data_manager_impl_private.cc` |
| `--vmodule` 的匹配规则 | 未查。源码在 `ext-src\google-dawn-adapter-2\chromium\base\vlog.cc` |
| 开发板上的 Edge 158 是否给 GPU 进程打开 `MicrosoftSignedOnly`；测试签名模式下测试签名的映像能否通过这一策略 | 仍查不到（Edge 不公开源码；公开文档未写）。由判据切片 `sigpolicy` 与 `r-edge-webgpu.sh` 的 `thirdparty` 运行判定 |
