# WebGPU 对驱动的要求

本文件写 Edge 的 WebGPU 怎样使用 D3D12、它对驱动的要求与每项要求在本驱动上的现状，以及页面与脚本的设计选择。运行方法、结果行与验证记录见 [testing.md](testing.md)，组件介绍见 [README.md](README.md)。

## 概述

WebGPU 是浏览器的图形与计算接口。Dawn 是 Chromium 的 WebGPU 实现，在 Windows 上缺省用 D3D12 后端：它建一台 D3D12 设备，按 D3D12 的能力规划资源绑定层级、着色器模型与各项限制，再把 WebGPU 的命令翻译成 D3D12 的命令。

Chromium 在 Windows 上按厂商号过滤 WebGPU：名单里只有 AMD、Intel、微软与 NVIDIA，其余厂商记 `WindowsLimitedSupport`，除非启动时加了 `--enable-unsafe-webgpu` `[参考: ext-src\google-dawn-d3d12\chromium\gpu\config\webgpu_blocklist_impl.cc:73-102]`。本 GPU 的厂商号不在名单里。因此，脚本加这个开关，页面才能取到本适配器。

Dawn 对功能等级的要求是 11_1，或 11_0 加资源绑定层级不低于 2 `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\PhysicalDeviceD3D12.cpp:298-313]`；着色器模型不低于 5.1 `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\D3D12Info.cpp:179-210]`。

## 对驱动的要求

| 要求 | 来源 | 本驱动现在的回答 | 归属模块 |
|---|---|---|---|
| 功能等级 11_1，或 11_0 加资源绑定层级 2 | `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\PhysicalDeviceD3D12.cpp:298-313]` | 等级由驱动逐项判定，`RK_D3D12_LEVEL` 只作上限；设 `RK_D3D12_LEVEL=11_0` 时报 11_0，1006 报 `ResourceBindingTier=2`，满足（开发板实测） | [能力回答](../../loading/caps/README.md)（`D12-LOAD-CAPS`）、[功能等级的逐项判定](../../loading/feature-level-11-1/README.md) |
| 着色器模型 5.1 起 | `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\D3D12Info.cpp:179-210]` | 1012 报 5.1 与 6.0～6.8，满足 | [着色器模型报告](../../sm6/sm-caps/README.md)（`D12-SM6-CAPS`） |
| 图形管线、渲染目标、离屏纹理的拷贝与读回 | 页面的绘制与计算 | 由 D3D12 前端提供；开发板上未验证 | [绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[纹理与格式](../../textures/README.md)（`D12-TEX`） |
| 计算管线与 UAV 缓冲的读回 | 页面的计算一项 | 由 D3D12 前端提供；开发板上未验证 | [DXIL 着色器与计算管线](../../shaders/README.md)（`D12-DXIL`） |
| 适配器的厂商号在 Chromium 的名单里，或启动时加 `--enable-unsafe-webgpu` | `[参考: ext-src\google-dawn-d3d12\chromium\gpu\config\webgpu_blocklist_impl.cc:73-102]` | 与驱动无关；本 GPU 的厂商号不在名单里，脚本加开关 | 第三方：Chromium |
| 为页面取适配器的 GPU 进程不被 D3D12 关闭开关挡住 | 本项目的 D3D12 缺省打开，只有本进程的环境变量 `RK_D3D12=0` 或文件 `rk_d3d12_off.txt` 关闭 | 满足，放行行写 `(d3d12 on: default)`。带沙箱时沙箱里的 GPU 进程没有调用到 `OpenAdapter12`，挡住它的不是开关（开发板实测）；缺 D3D12 与 Vulkan 两项的原因在下一行 | [开关与放行](../../loading/policy/README.md)（`D12-LOAD-POL`） |
| 降权之后才装的用户态驱动文件满足 GPU 沙箱"只装载微软签名的映像"的缓解策略 | Chromium 的 GPU 沙箱在降权时打开 `MicrosoftSignedOnly`；D3D12 运行时与 Vulkan 加载器在降权之后才装本驱动的文件（[platform.md](platform.md#带沙箱时缺少本适配器的可能原因)） | 不满足：驱动包只做测试签名，`rk3588gpu_umd12.dll` 与 `vulkan_panfrost.dll` 在这一策略下映射被拒 `[推断]`，开发板读数待判据切片 `sigpolicy` 确认。D3D11 用户态驱动在降权之前已装入，不受影响 | [签名](../../../install/package/signing/README.md)（`INS-PKG-SIGN`） |

## 页面与脚本的设计

- 页面请求适配器时用 `navigator.gpu.requestAdapter({ powerPreference: 'high-performance' })`，不请求兼容模式。返回空时结果行写 `reason=requestAdapter returned null`。
- 绘制用 64×64 的 `rgba8unorm` 离屏纹理：清成 (0.05, 0.05, 0.06, 1)，画覆盖中心的三角形，颜色 (0.35, 0.65, 1.0, 1.0)，用 `copyTextureToBuffer` 读回中心像素。`copyTextureToBuffer` 的行距按 256 字节对齐。
- 计算用 256 个 `u32`，`out[i] = 3*i + 1`，读回后求和。
- 页面在画布上也画同一帧，只提交一次，没有 `requestAnimationFrame` 循环。画面是深灰底色上一帧静止的浅蓝三角形，符合测试画面的防闪烁规则，Linkr 截图即为最终画面。
- 脚本的 `d3d12` 模式把页面复制到 `C:\rock5t\apps\d3d12\webgpu-d3d12.html`，在现有参数之外加 `--enable-unsafe-webgpu` 与 `--enable-webgpu-developer-features`，经 `x8-run1.ps1` 的 `-SetEnv RK_D3D12=1 -SetEnv RK_D3D12_LEVEL=11_0` 启动 Edge。运行前没有文件开关 `C:\rock5t\rk_d3d12_on.txt` 时脚本建它（内容是本次运行的标记串）并给 `BUILTIN\Users` 与 `ALL APPLICATION PACKAGES` 显式授读；Edge 结束后，或脚本被中断、出错退出时（`trap … EXIT`，`INT`、`TERM` 转为退出），在开发板上核对文件内容等于本次标记串再删掉。运行前已有的、内容不是本次标记串的都不动。第四个参数写 `nosandbox` 时另加 `--disable-gpu-sandbox`。
- 不给第三个参数时脚本运行兼容页 `webgpu-compat.html`，参数与结果行的取法逐字不变。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 加 `--enable-unsafe-webgpu` | 本 GPU 的厂商号不在 Chromium 的名单里，不加时取不到适配器 | 等 Chromium 放行本 GPU | `[参考: ext-src\google-dawn-d3d12\chromium\gpu\config\webgpu_blocklist_impl.cc:73-102]` |
| 设备要 11_0 加资源绑定层级 2 | Dawn 在 11_0 上的最低要求；脚本的等级上限是 11_0，逐项判定也可能只到 11_0 | 要求 11_1 | `[参考: ext-src\google-dawn-d3d12\src\dawn\native\d3d12\PhysicalDeviceD3D12.cpp:298-313]` |
| 只画一帧，不进动画循环 | 判据是读回的像素，不是帧率；静止画面也符合防闪烁规则 | 动画循环 | 测试画面的防闪烁规则 |
| 离屏纹理读回与画布画面分开 | 读回给出数值判据，画布给出 Linkr 截图的人工判据；两者是同一帧 | 只读回，不画到画布 | 判据要能自动核对 |
| 用 `--disable-gpu-sandbox` 做对照 | 两次只差 GPU 沙箱，结果不同时原因限定在沙箱 | 只看一种启动方式 | 带沙箱的 GPU 进程不写驱动日志 |
| 另用 `--allow-third-party-modules` 做对照（`thirdparty`） | 只撤掉映像签名策略、保留沙箱的其余部分；与缺省一次结果不同时，原因限定在这一策略 | 只用 `--disable-gpu-sandbox` | Chromium 只凭这个开关决定是否打开该策略（[platform.md](platform.md#带沙箱时缺少本适配器的可能原因)） |
| 判据切片在开发板上自己打开 `MicrosoftSignedOnly` 再映射本驱动的文件，不经 Edge | 直接核对"测试签名模式下测试签名的映像能否通过这一策略"，与浏览器的版本和启动方式无关；映射用 `DONT_RESOLVE_DLL_REFERENCES`，文件里的代码不运行 | 只看 Edge 的页面结果 | 签名策略在映射映像时核对（[platform.md](platform.md#带沙箱时缺少本适配器的可能原因)） |
| D3D12 开关用文件，环境变量同时保留 | 文件开关不经环境变量；保留环境变量使放行行的来源（`env` 或 `file`）表明该进程看没看到环境变量 | 只设环境变量；缺省打开 D3D12 | [开关与放行](../../loading/policy/README.md)：文件来源用于不能逐进程设置环境变量的进程 |
| 文件开关按内容标记删除，脚本退出时由 `trap` 再删一次 | 文件存在期间开发板上所有 D3D12 进程都用本驱动，残留会改变其后各项测试的条件；按标记串核对内容，不误删运行前已有或别的运行建的文件 | 只在正常结束时删；按"本次是否建过"删 | 中断时残留；建文件的 ssh 返回前被中断时，本地不知道远端是否已经建成 |
| 建文件后显式授读 `S-1-5-32-545` 与 `S-1-15-2-1` | 沙箱进程的受限令牌按限制组核对访问，AppContainer 按包 SID 核对；显式授读使"读不到文件"不成为第三种可能，授权结果存进证据 | 依赖目录继承的权限 | 继承的权限因目录而异，证据里看不出沙箱进程能否读到 |
| 结果只写一行 `console.log` | Edge 的日志按行取，脚本按 `WEBGPU-D3D12 RESULT` 找最后一行 | 写多行结果 | 与兼容页同一取法 |

## 已知限制

- 为页面取适配器的 GPU 进程在沙箱里不写 `d3d12umd-*.log`，脚本对它只写一行 `D3D12 NOTE`；它的放行行只能经调试输出取得。取证方法见 [testing.md](testing.md)"取适配器的取证"一节。
- 等级上限 `RK_D3D12_LEVEL` 只有环境变量的形式。沙箱里的进程看不到它时，等级是逐项判定的结果，不受这个上限约束。
- 测试签名的驱动包上，带 GPU 沙箱的 Edge 用不上本适配器的 D3D12 与 Vulkan（原因见 [platform.md](platform.md#带沙箱时缺少本适配器的可能原因)）。开发板验证用 `r-edge-webgpu.sh` 的 `thirdparty`（只撤掉映像签名策略）或 `nosandbox`。
- WebGPU 的 `adapter.info` 在实际浏览器里可能只给出部分字段，页面按给出的字段写结果行。
- 页面只覆盖一次绘制与一次计算，不覆盖浏览器自身的多线程命令录制、交换链呈现与设备的丢失恢复。
