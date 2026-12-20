---
id: D12-LAYR-WGPU
title: WebGPU
paths:
  - mesa/tests/webgl/webgpu-d3d12.html
  - tools/board/r-edge-webgpu.sh
---
# WebGPU

Edge 经 Dawn 的 D3D12 后端在本项目适配器上画一帧并运行一次计算。

## 职责

- 记录 Edge 的 WebGPU 走 Dawn 的 D3D12 后端时对驱动的要求，以及每项要求在本驱动上的现状。
- 用页面 `webgpu-d3d12.html` 确认 Edge 的 GPU 进程取到本项目的适配器，并能完成一次绘制与一次计算。
- 用 `tools/board/r-edge-webgpu.sh` 的 `d3d12` 模式在开发板上运行页面并取回 GPU 进程的 D3D12 日志。

## 边界

| 不管什么 | 归谁 |
|---|---|
| Dawn 与 Chromium 的 WebGPU 实现 | Chromium 与 Edge（第三方） |
| Chromium 的厂商名单与 WebGPU 开关 | Chromium 的 GPU 配置，规则见 [design.md](design.md) |
| 本项目的 D3D11 后端 WebGPU 兼容页 | [应用与样例的验证](../../../d3d11/validation/samples-apps/README.md)（`D11-VAL-APPS`） |
| D3D12 的图形管线、描述符与读回 | [绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[绑定与描述符](../../binding/README.md)（`D12-BIND`） |

## 代码位置

| 文件 | 内容 |
|---|---|
| mesa 的 `tests/webgl/webgpu-d3d12.html` | 请求适配器、画一帧三角形、运行一次计算并读回，结果写成一行 |
| `tools/board/r-edge-webgpu.sh` | 复制页面到开发板、启动 Edge、取回 GPU 进程日志、映像被拒的记录与 Linkr 截图 |

## 现状

- 页面与脚本的 `d3d12` 模式：电脑上用本机的 NVIDIA 显卡运行页面时结果行是 `WEBGPU-D3D12 RESULT pass`，中心像素 `89,166,255,255`，计算 `sum=98176`。
- 本驱动的 D3D12 缺省打开，为页面取适配器的 GPU 进程在驱动日志里写 `OpenAdapter12: ACCEPT … (d3d12 on: default)`（[开关与放行](../../loading/policy/README.md)）。脚本在运行期间仍建文件 `C:\rock5t\rk_d3d12_on.txt`、给 Edge 设 `RK_D3D12=1` 与 `RK_D3D12_LEVEL=11_0`：前两项不影响放行（只有 `RK_D3D12=0` 与 `rk_d3d12_off.txt` 关闭 D3D12），等级上限与缺省的 `11_0` 相同。功能等级由驱动逐项判定；Dawn 在 11_0 时要求资源绑定层级不低于 2，本驱动 1006 报 `ResourceBindingTier=2`。
- Chromium 的厂商名单不放行本 GPU 的厂商号，脚本加 `--enable-unsafe-webgpu`；不加时记 `WindowsLimitedSupport`，取不到本适配器。
- 开发板上，带 GPU 沙箱的 Edge 取到 SwiftShader；加 `--allow-third-party-modules`（保留沙箱，只撤掉映像签名策略）或 `--disable-gpu-sandbox` 时取到本适配器，绘制与计算的读数都对。带沙箱时 Dawn 列出的本适配器只剩 D3D11 一项，D3D12 与 Vulkan（本项目的 Vulkan 驱动）两项都没有。原因是 GPU 沙箱在降权时打开"只装载微软签名的映像"的缓解策略：D3D11 用户态驱动在降权之前已装入，降权之后才装的 D3D12 用户态驱动与 Vulkan 驱动只有测试签名，映射时被拒。开发板实测：打开这一策略的进程映射 `rk3588gpu_umd12.dll`、`rk3588gpu_umd.dll` 与 `vulkan_panfrost.dll` 都返回错误 577，`d3d12.dll` 正常映射；缺省运行时代码完整性日志记下 `msedge.exe` 拒绝装载 `rk3588gpu_umd12.dll`；带 `--allow-third-party-modules` 时没有这条记录。依据见 [platform.md](platform.md)，判读表与读数见 [testing.md](testing.md)。

## 已知限制

- 缺省设置的 Edge 经 WebGPU 的 D3D12 与 Vulkan 后端使用本适配器：Edge 的 GPU 进程打开"只装载微软签名的映像"，本驱动的 D3D12 与 Vulkan 用户态驱动只有测试签名，映射时被拒，页面改用 SwiftShader。驱动取得微软签名之前，启动参数加 `--allow-third-party-modules` 时页面使用本适配器。浏览器的 H.264 硬件编码同因受限，见[硬件 MFT 的已知限制](../../../video/encode/hmft/README.md#已知限制)。

## 验证

| 级别 | 组名或切片 | 覆盖内容 | 命令 |
|---|---|---|---|
| L2 | `D12-LAYR-WGPU` | 本模块的单测覆盖与开发板检查，见 [testing.md](testing.md) | `pwsh -NoProfile -File mesa/build.ps1 -Test` |

## 本目录的文件

- [design.md](design.md)：Dawn 的建设备条件、对驱动的要求与页面与脚本的设计选择。
- [platform.md](platform.md)：Chromium 与 Dawn 选适配器的判定次序、Dawn 的硬性要求与本驱动的回答、开发板上 Edge 的进程与日志、带 GPU 沙箱时缺少本适配器的原因与修法。
- [testing.md](testing.md)：页面与脚本的运行方法、结果行、判据、取适配器的取证、开发板判据与判读表、验证记录。
- `board-checks.psd1`：开发板判据（切片 `sigpolicy`），由 `tools\ci\board-run.ps1` 读取。
- [troubleshooting.md](troubleshooting.md)：页面取到 SwiftShader 时的现象、原因、查法与处理。

## 测试页面

页面 `mesa/tests/webgl/webgpu-d3d12.html` 经 Dawn 的 D3D12 后端请求 WebGPU 适配器，用于确认 Edge 的 GPU 进程取到本项目的适配器，并能完成一次绘制与一次计算。结果写成一行 `WEBGPU-D3D12 RESULT pass|fail adapter=<vendor/architecture/description> pixel=<r,g,b,a> sum=<n> reason=<原因>`，经 `console.log` 输出。

| 项 | 做法 | 判据 |
|---|---|---|
| 适配器 | `navigator.gpu.requestAdapter({ powerPreference: 'high-performance' })`，不请求兼容模式；打印 `adapter.info` 的 `vendor`、`architecture`、`description` | 取到适配器；返回空时 `reason=requestAdapter returned null` |
| 绘制 | 64×64 `rgba8unorm` 离屏纹理，清成 (0.05, 0.05, 0.06, 1)，画覆盖中心的三角形（0.35, 0.65, 1.0），`copyTextureToBuffer` 读回中心像素 | `pixel=89,166,255,255` |
| 计算 | 256 个 `u32`，`out[i] = 3*i + 1`，页面读回缓冲后求和 | `sum=98176`，`out[255]=766` |

页面在画布上另画同一帧：深灰底色上一帧静止的浅蓝三角形，只提交一次绘制，没有动画循环，符合不闪烁规则，Linkr 截图即为最终画面。

脚本的用法：

```bash
bash tools/board/r-edge-webgpu.sh webgpu-d3d12 <证据目录> d3d12
```

- 页面复制到开发板的 `C:\rock5t\apps\d3d12\webgpu-d3d12.html`。Edge 另加 `--enable-unsafe-webgpu` 与 `--enable-webgpu-developer-features`：Chromium 的厂商名单只放行 AMD、Intel、微软、NVIDIA 与 Qualcomm，其余厂商记 `WindowsLimitedSupport`，不加 `--enable-unsafe-webgpu` 时取不到本适配器 [参考: ext-src/google-dawn-d3d12/chromium/gpu/config/webgpu_blocklist_impl.cc:73-103]。
- 本驱动的 D3D12 缺省打开，下面的文件与 `RK_D3D12=1` 不影响放行，`RK_D3D12_LEVEL=11_0` 与缺省等级相同。脚本运行前没有文件 `C:\rock5t\rk_d3d12_on.txt` 时建它并显式授读，Edge 结束后或脚本被中断时核对内容等于本次标记串再删掉；另给 Edge 的进程设 `RK_D3D12=1` 与等级上限 `RK_D3D12_LEVEL=11_0`。Dawn 在功能等级 11_0 时要求资源绑定层级不低于 2 [参考: ext-src/google-dawn-d3d12/src/dawn/native/d3d12/PhysicalDeviceD3D12.cpp:298-313]。
- 第四个参数写 `nosandbox` 时另加 `--disable-gpu-sandbox`，用于与带沙箱的一次对照。
- 结束后脚本列出本次新出现的 `C:\rock5t\tmp\d3d12umd-*.log`，复制到证据目录，并打印其中的 `OpenAdapter12:` 行；没有新日志时写一行 `D3D12 NOTE`，不判失败。
- 不给第三个参数时脚本运行兼容页 `webgpu-compat.html`，参数与结果行的取法不变。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[绘制、拷贝与 Bundle](../../draw/README.md)（`D12-DRAW`）、[资源共享与互操作](../../sharing/README.md)（`D12-SHR`）
被依赖：无
<!-- docs-tree:deps:end -->
