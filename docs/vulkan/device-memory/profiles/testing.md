# 版本与档案核对的测试

本文件写探针 `vkprofile` 的构建、电脑上两台设备的结果、开发板判据与验证记录。判定方法见 [design.md](design.md)。

## 构建

1. 编 x64 与 ARM64 两个架构。

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only vkprofile
   ```

   ```
   pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64 -Only vkprofile
   ```

   结果：末行 `BUILD-TESTS PASS arch=x64 programs=1 warnings=0 machine=X64` 与 `BUILD-TESTS PASS arch=arm64 programs=1 warnings=0 machine=ARM64`。两个 exe 的静态依赖只有系统 DLL；`vulkan-1.dll` 在运行时用 `LoadLibraryW` 加载，不出现在依赖表里。

## 电脑上的结果

两台真实设备各运行一次 x64 产物，结论如下。

| 设备 | Roadmap 2022 | Roadmap 2024 | Roadmap 2026 | 末行 |
|---|---|---|---|---|
| NVIDIA GeForce RTX 4070 SUPER（API 1.4.341） | 支持，缺 0 项 | 支持，缺 0 项 | 支持，缺 0 项 | `RESULT profiles=3 supported=3 exit=0` |
| Intel UHD Graphics 770（API 1.4.323） | 支持，缺 0 项 | 支持，缺 1 项 | 不支持，缺 15 项 | `RESULT profiles=3 supported=2 exit=0` |

NVIDIA 的三行结论：

```
PROFILE VP_KHR_roadmap_2022 api=1.3.204 device_api=1.4.341 supported=1 missing=0
PROFILE VP_KHR_roadmap_2024 api=1.3.276 device_api=1.4.341 supported=1 missing=0
PROFILE VP_KHR_roadmap_2026 api=1.4.328 device_api=1.4.341 supported=1 missing=0
RESULT profiles=3 supported=3 exit=0
```

Intel 的三行结论与缺项：

```
PROFILE VP_KHR_roadmap_2022 api=1.3.204 device_api=1.4.323 supported=1 missing=0
PROFILE VP_KHR_roadmap_2024 api=1.3.276 device_api=1.4.323 supported=1 missing=1
MISSING VP_KHR_roadmap_2024 Unsupported feature condition: VkPhysicalDeviceLineRasterizationFeaturesKHR::rectangularLines == VK_TRUE
PROFILE VP_KHR_roadmap_2026 api=1.4.328 device_api=1.4.323 supported=0 missing=15
RESULT profiles=3 supported=2 exit=0
```

- Intel 的 `missing=1` 不代表 2024 不受支持：档案的 2024 段有六个候选块（`line0`～`line5`），库先试 `line0`，因 `rectangularLines` 不满足，再试 `line1`，满足，能力组算满足，因此 `supported=1`。`missing` 是库报出的条件条数。
- Intel 的 2026 缺 15 项：2 项是限值（`maxDescriptorSetInputAttachments` 与 `maxPerStageDescriptorInputAttachments` 都要求不小于 8），1 项是特性（`rectangularLines`），12 项是扩展（`VK_KHR_cooperative_matrix`、`VK_KHR_copy_memory_indirect`、`VK_KHR_depth_clamp_zero_one`、`VK_KHR_maintenance8`、`VK_KHR_maintenance9`、`VK_KHR_pipeline_binary`、`VK_KHR_present_id2`、`VK_KHR_present_mode_fifo_latest_ready`、`VK_KHR_present_wait2`、`VK_KHR_robustness2`、`VK_KHR_shader_untyped_pointers`、`VK_KHR_swapchain_maintenance1`）。
- 两台设备的退出码都是 0；档案不受支持也是 0，结论看 `supported` 与 `MISSING` 行。

## 开发板测试

切片 `VK-DEV-PROF:roadmap`（[board-checks.psd1](board-checks.psd1)）在服务会话里离屏运行探针，按架构各两次。探针在驱动包的 `vulkan\` 目录或传到板上运行都可以：它经系统的 Vulkan 装载器找驱动。

1. 带 `RK_VK_CMAT=1` 运行 `vkprofile`（ARM64 与 x64 各一次），取回标准输出。v10 缺省不报协作矩阵，所以这一步显式打开它。

   期望：Roadmap 2022 与 2024 各 `supported=1`；`PROFILE VP_KHR_roadmap_2026` 为 `supported=0 missing=1`，唯一一行 `MISSING VP_KHR_roadmap_2026` 是 `Unsupported extension: VK_KHR_fragment_shading_rate`，没有其它 2026 缺项；末行 `RESULT profiles=3 supported=2 exit=0`。设备 API 版本随驱动包，判据只要求不小于档案的 1.4.328。

2. 同一命令带 `RK_VK_CMAT=0` 再运行一次（ARM64 与 x64 各一次；v10 上不写这个变量时缺省也是关）。

   期望：2026 为 `missing=2`，两行缺项分别是 `VK_KHR_cooperative_matrix` 与 `VK_KHR_fragment_shading_rate`；2022 与 2024 仍 `supported=1`；末行 `RESULT profiles=3 supported=2 exit=0`。

两步的检查都在 `board-checks.psd1` 里逐条写出，另核对两次的内核日志没有页错误与 `CS_FATAL`。2026 若另出现特性行（`pipelineFragmentShadingRate` 一类），按"全部 2026 缺项都与片元着色速率有关"改写判据并写明；本机证据与此前开发板的记录里，库对缺失的扩展不另列其特性。

探针不开窗口，屏幕上没有输出。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-DEV-PROF:roadmap`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

`源码` 行列探针 `vkprofile` 与 PanVK 报告设备特性、扩展与限值的 `panvk_vX_physical_device.c`：档案的结论只随这两处变。`unit` 是"构建"第 1 步的 x64 一次（探针的判定逻辑在开发板上验，电脑上只核对能编、无告警）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:mesa/tests/vkprofile/vkprofile.cpp`、`mesa:src/panfrost/vulkan/panvk_vX_physical_device.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/tests/build-tests.ps1 -Arch x64 -Only vkprofile` | `^BUILD-TESTS PASS arch=x64 programs=1 warnings=0 ` |
| `roadmap` | 切片 | `VK-DEV-PROF:roadmap` | — |

## 验证记录

| 日期 | 驱动包 | 架构 | 档案结论与缺项 |
|---|---|---|---|
| 2026-11-27 | 30.0.1127.640 | ARM64 | `device_api=1.4.335`。Roadmap 2022 支持，缺 0 项；Roadmap 2024 支持，缺 0 项；Roadmap 2026 不支持，缺 7 项，末行 `RESULT profiles=3 supported=2 exit=0`。2026 的缺项：特性 0 项；限值 0 项；扩展 7 项：`VK_KHR_cooperative_matrix`、`VK_KHR_copy_memory_indirect`、`VK_KHR_fragment_shading_rate`、`VK_KHR_present_mode_fifo_latest_ready`、`VK_KHR_shader_untyped_pointers`、`VK_KHR_swapchain_maintenance1`、`VK_KHR_workgroup_memory_explicit_layout` |
| 2026-11-27 | 30.0.1127.640 | x64 | 与 ARM64 相同：三行 `PROFILE` 与七行 `MISSING` 逐字相同 |
| 2026-12-07 | 30.0.1207.336 | ARM64、x64 | `device_api=1.4.337`。缺省开关下 Roadmap 2022、2024 支持，缺 0 项；Roadmap 2026 不支持，只缺 `VK_KHR_fragment_shading_rate` 1 项（硬件没有可变速率着色），末行 `RESULT profiles=3 supported=2 exit=0`。关掉协作矩阵（`RK_VK_CMAT=0`）的一次另缺 `VK_KHR_cooperative_matrix`，共 2 项。上两行的其余 5 项都已补上 |
