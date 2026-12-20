# 所有阶段的 UAV 的测试

上级：[所有阶段的 UAV](README.md)。设计见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

单测在两个已有的可执行文件里，各自留在原组（套件 `d3d12`）：`d3d12_gfx_shader_compile_test`（名称 `D12-GSH-COMP`）测真编译交出的四位，`d3d12_pipeline_gfx_test`（名称 `D12-PSO-GPSO`）测管线状态的建成、建成行与拒绝。

## 真编译一侧（`D12-GSH-COMP`）

设备：假 kmod 上建的内部物理设备与逻辑设备，四套描述符集布局，与图形阶段编译的其余用例同一台。根签名两张：带静态采样器的那一张给别的用例，本模块另建一张 UAV 表（`u0`、space0、1 个描述符、可见性 ALL）。语料经图形翻译入口现译成 SPIR-V，再交 `panvk_d3d12_internal_gfx_shader_compile`。

| 用例 | 输入 | 核对 |
|---|---|---|
| 顶点段写内存 | `gfx_vs_uav` 加常量颜色像素，三角形拓扑、一个 `R8G8B8A8_UNORM` 渲染目标、采样数 1 | 编成；摘要的 `vertex_writes_memory`、`vertex_software_variant`、`vertex_stores_and_atomics` 都为真，`fragment_writes_memory` 为假；着色器对象变体 1 的二进制非空，`panvk_shader::writes_memory` 为真 |
| 像素段写内存 | `gfx_vs_position` 加 `gfx_ps_uav`，状态同上 | 编成；`fragment_writes_memory` 为真，顶点段两位为假 |
| 设备没有这项特性 | `gfx_vs_uav` 加常量颜色像素，物理设备的报告临时把 `vertexPipelineStoresAndAtomics` 改成假，另建一台内部逻辑设备 | 编成；`vertex_writes_memory` 仍为真，`vertex_stores_and_atomics` 为假，`vertex_software_variant` 为假 |
| 填充模式 | `gfx_vs_position` 加常量颜色像素，物理设备的报告临时把 `fillModeNonSolid` 改成真，另建一台内部逻辑设备；编译状态的 `wireframe` 先假后真 | 两次都编成，顶点段不写内存；实心时 `vertex_software_variant` 为假，线框时为真 |

第三条是本模块的关键一条：写内存一位不依赖启用特性，特性一位单独报出，软件变体按特性编不编。前两条的状态是实心，顶点段不写内存时软件变体为假。四条都打一行 `info`，写出字节数与各位的取值。

## 管线状态一侧（`D12-PSO-GPSO`）

设备：假运行时建的设备，后端表是假后端；两段翻译、阶段链接与顶点输入翻译走真的实现。着色器对象由 `gfx_vs_position` 与 `gfx_ps_uav` 的语料建出，根签名是一张 UAV 表（`u0`、space0、1 个描述符、可见性 ALL），一个 `R8G8B8A8_UNORM` 渲染目标。编译结果由 `d3d12_fake_backend_set_gfx_vertex_summary` 注入。

| 用例 | 注入 | 核对 |
|---|---|---|
| 顶点段写内存、特性报真 | `(true, true, true, false)` | 建成；建成行含 `, uav vertex=1 sw-variant=1 fragment=0`；摘要的两位为真、片元段一位为假 |
| 像素段写内存、特性报假 | `(false, false, false, true)` | 建成（像素段写内存不拒绝）；建成行含 `, uav vertex=0 sw-variant=0 fragment=1`；摘要的片元段一位为真 |
| 顶点段写内存、特性报假 | `(true, false, false, false)` | 回 `E_NOTIMPL`；原因含 `writes memory (vertex_writes_memory=1) but the internal device does not enable feature vertexPipelineStoresAndAtomics (reported value FALSE by the physical device)` 与 `E_NOTIMPL (0x80004001) returned to the runtime`；存活管线状态为 0；后端调用比之前多两笔，第二笔是 `gfx_shader:destroy` |

`d3d12_fake_backend_reset` 在每次 `setup()` 里经 `d3d12_fake_backend_install` 调一次，三假一真的缺省值不会漏到下一条用例。

## 真实输入

- 写内存的三位与设备特性一位都是布尔，两态各测一遍：特性报真（驱动缺省，`gfx_shader_compile_test` 的主设备）与报假（临时改物理设备的报告，对应开发板上关掉几何着色器开关时 PanVK 不报这一项的形态）。
- 开发板上还没有执行过写 UAV 的顶点或像素着色器，因此没有实收的摘要值可录。两份语料用 Windows Kits 10.0.26100.0 的 dxc 实编（`dxcompiler.dll: 1.8 - 1.8.2502.11`），程序头与签名形状按编出的容器核对。
- 根签名的可见性取 `D3D12DDI_SHADER_VISIBILITY_ALL`，与其它图形用例一致；本模块的判定不看可见性。
- 本机单测（假 kmod）的设备特性行（内部逻辑设备的建成行，八项逐项写出）里 `vertexPipelineStoresAndAtomics` 一项是 1（`RK_VK_GS` 缺省打开）。开发板上还没有核对这一行，上板时按[内部设备的设计](../../backend/device-mode/design.md)的"上板时按这一行核对启用的名单"核对。特性报假的形态是同一行的这一项为 0。

## 验证记录

- 全库单测：`Ok: 221 / Fail: 1 / Skipped: 1`，`d3d12` 套件 73 项全过。唯一 FAIL 是 `pan_wddm_kmod_video`，由同一时段另一批改动修改共享契约头 `driver/rk3588gpu_wddm.h` 所致，与本次改动无关。
- 改动的编译单元 0 警告（x64 与 ARM64 各一次）。
- ARM64 驱动的产物 `rk3588gpu_umd12.dll` 21 219 840 字节，导出只有 `OpenAdapter12`。
