# panfrost 计算能力的测试

- 文档号：`CMP-RCL-PCAPS`。

## 与板上 Vulkan 报告上限的对照

同一块 Mali-G610 上，panvk 报告的 Vulkan 上限与本模块报告的 OpenCL 上限一致：

| 量 | 板上 Vulkan（panvk） | gallium panfrost | 一致 |
|---|---|---|---|
| 一组的总线程数 | `maxComputeWorkGroupInvocations` 1024 | `max_threads_per_block` 1024 | 是 |
| 每个方向的线程数 | `maxComputeWorkGroupSize` 1024 x 1024 x 1024 | `max_block_size[0..2]` 1024 x 1024 x 1024 | 是 |
| 共享内存（字节） | `maxComputeSharedMemorySize` 32768 | `max_local_size` 32768 | 是 |

这块板上 panvk 报告的是同样三个数：一组 1024 线程、1024 x 1024 x 1024、32768 字节共享内存。设备 Mali-G610、`gpu_id` 0xa8670005（开发板实测）。

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `CMP-RCL-PCAPS`（C 单测，meson 测试名 `pan_compute_caps`） | arch 10（板上设备）的三个数与板上 Vulkan 报告的上限逐项相等；Vulkan 的"每个方向不低于总线程数"约束；arch 6、7、9、10、12、13 都是 1024；arch 4、5 是 128 且每个方向等于总线程数；arch 5 与 6 的分界；4～13 全部架构的共享内存都是 32768 | `meson test -C <OpenCL x64 单测构建目录> pan_compute_caps` |
| 子组数的降级（C 单测，meson 测试名 `pan_nir_lower_num_subgroups`） | 内核把 `get_num_sub_groups()` 的返回值写进缓冲。工作组大小可变：降级后没有 `load_num_subgroups`，读一次 `load_workgroup_size`，把这条读换成常数并折叠后，写进缓冲的值等于线程数向上取整除以子组宽。工作组大小固定：降级后没有 `load_num_subgroups`，也不读 `load_workgroup_size`，写进缓冲的值是常数。整链：可变内核（另读子组号）照 `panfrost_shader_compile` 的次序走降级、编译器的前后处理与系统值降级，系统值里有 `PAN_SYSVAL_LOCAL_GROUP_SIZE`，编出非空二进制 | `meson test -C mesa\build\c-x64t pan_nir_lower_num_subgroups` |

| 超大派发的分段步长（Rust 单测，meson 测试名 `libmesa_rust_util_test`，模块 `launch_grid_steps_test`） | 16383×16×1 个工作组、每组 1×1024 个线程（开发板实测：16383×16384 的 `r8g8b8a8_unorm` 图像，1,073,741,824 字节）切成 16 段、每段 16,776,192 个线程；8191×16384 与 16383×8192 各切成 8 段；16×16383×1 个工作组、每组 1024×1 切成 16 段；4096×4096 个线程恰好等于上限、不切；上限为 0 不切；一行就超过上限时行内也切；一个工作组超过上限时每段一个工作组 | `meson test -C <OpenCL 的 x64 构建目录> libmesa_rust_util_test` |

子组数单测的工作组大小取 1024、32 x 32、8 x 8 x 16（一维、二维、三维各 64 个子组，是 Mali-G610 的上限：每组 1024 个线程、子组宽 16，开发板实测），另加 1008（63 个）、16 与 4 x 4（1 个）、17（2 个）、1 与 15（不满一个子组，1 个）、3 x 5 x 7（7 个）、1023（64 个，最后一个不满）；子组宽 16、8、4 各核一遍。没有降级时，前两组用例报 `load_num_subgroups left 1 (want 0)` 而失败，整链用例不运行（运行会在编译器里断言中止）。

单测的输入是板上的原值，不是设想值：1024、1024 x 1024 x 1024、32768 照日志行原样写进测试（开发板实测）。

注册位置在 `src/panfrost/lib/kmod/meson.build`：默认 x64 构建的 `-Dgallium-drivers=` 为空，不会进 `src/gallium/drivers/panfrost/meson.build`；开 gallium panfrost 的档由 `if not with_gallium_panfrost` 跳过，免得同名测试注册两次。ARM64 交叉档的测试程序在 x64 主机上无法运行，因此只在 x64 host 注册。

图像填充的分层清除没有本模块的单测：分段的单测与开发板判据见 [panfrost Windows 后端的测试](../../../d3d-umd/gallium/panfrost-win/testing.md)。

## 开发板测试

1. 编两档：

   ```
   pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch arm64 -Src <mesa 源码树> -BuildDir <OpenCL arm64 构建目录>
   pwsh -NoProfile -File mesa\build-opencl.ps1 -Arch x64  -Src <mesa 源码树> -BuildDir <OpenCL x64 构建目录>
   ```

   结果：两条命令退出码 0，本模块的文件 0 警告。

2. 运行单测：

   ```
   pwsh -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <OpenCL x64 单测构建目录>
   ```

   结果：末几行 `Ok: 53`、`Fail: 0`，其中 `pan_compute_caps` 一条为 `OK`。

3. 子组数：板上运行 `api/test_api sub_group_dispatch`。结果：`sub_group_dispatch passed`，标准错误里没有 `Assertion failed: !b->shader->info.workgroup_size_variable`。这个用例按子组数 64 到 1 逐个取工作组大小，核内核里 `get_num_sub_groups()` 的返回值。

4. 看 ARM64 档确实用了新取值：板上运行 `clprobe` 输出的设备信息里最大工作组是 1024、本地内存 32768，与 Vulkan 报告的上限相同。这一步随 rusticl 的上板验证一起做，本模块没有单独上板。

5. 超大派发的分段提交：板上单独运行 `basic/test_basic imagedim_non_pow2`，再运行 `Basic` 整组。结果：
   - `imagedim_non_pow2` 为 `Pass`；整组的失败子测试里没有它。
   - 标准错误有一行 `rusticl: launch of kernel test_image_dim with … threads (… work groups of …) exceeds 16777216 threads per submit (RUSTICL_MAX_LAUNCH_THREADS), split into … submits of at most … work groups (logged once per process)`；没有 `read-back waits refused` 与 `STATUS_GRAPHICS_GPU_EXCEPTION_ON_DEVICE` 行。
   - 内核日志里这个进程的每个 `submit fence` 到对应的 `retire: DMA_COMPLETED fence` 都短于 2 s。运行前后各数一次 `engine-reset` 与 `W tdr: ResetEngine` 的行数，差值都是 0。
   - 对照：设 `RUSTICL_MAX_LAUNCH_THREADS=0`（不切）单独运行 `imagedim_non_pow2`，失败重现，内核日志多一行 `engine-reset`。这一步只在要确认切分起了作用时做。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-23 | — | 开发板上 panvk 报告一组 1024 线程、1024 x 1024 x 1024、32768 字节共享内存；本模块取与之对齐 |
| 2026-11-13 | 30.0.1112.2321 | `basic/test_basic imagedim_non_pow2` 失败：16383×16384、工作组 1×1024 的派发（268,419,072 个线程）是一个提交，提交后 2.2 s 被系统的超时检测复位，此后 `clEnqueueReadImage` 返回 `CL_OUT_OF_RESOURCES` |
| - | 超大派发分段提交的代码 | 电脑上 `libmesa_rust_util_test` 9 条全过；x64 档自测 `OPENCL-SELFTEST: PASS`，`RUSTICL_MAX_LAUNCH_THREADS=7` 时 1,000,000 个线程的派发切成 15625 段，自测仍通过；未上开发板 |
