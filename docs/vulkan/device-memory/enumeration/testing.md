# 设备枚举的测试

本文件写设备枚举在开发板上的检查方法与验证记录。模块的做法见 [README.md](README.md) 与 [design.md](design.md)。

## 单元测试

枚举依赖 D3DKMT 与系统里的适配器，适配器的枚举与识别没有离线单测；适配器类型的判定由开发板上的适配器列表覆盖。

失败时的返回值有一个主机单测 `pan_wddm_kmod_create_fail`（mesa 源码 `src/panfrost/lib/kmod/pan_wddm_kmod_create_fail_test.c`，只在 x64 上运行）。它链接真实的 kmod 后端，传输层换成假表：

| 项 | 输入 | 核对 |
|---|---|---|
| 建 tiler 堆的状态码 | 内层状态与通道返回值各取 `0xC000009A`（开发板实测）、`0xC0000017`、`0xC01E0100`、`0xC00002B6`、`0xC0000022`、`0xC000000D`、`0xC0000001` | kmod 返回值依次是 `-ENOMEM`、`-ENODEV`、`-EACCES`、`-1`；`panvk_kmod_ret_to_result` 换成的 `VkResult` |
| 分配器逐次失败 | 分配器按 PanVK 的约定在第 1、2、3 次分配失败并把 `errno` 置成 `-ENOMEM` | 建 kmod 设备、VM、BO 各自返回空指针；返回时 `errno` 仍是 `-ENOMEM`；分页队列与分配的建、毁次数相等；分配器里没有留下的对象 |
| 枚举回调的处理 | 物理设备初始化的结果取 `VK_ERROR_OUT_OF_HOST_MEMORY`（开发板实测的那一次）、`VK_ERROR_INCOMPATIBLE_DRIVER` 等 | 前者停止枚举，其余跳过适配器 |
| tiler 堆初始块数 | 按内核驱动的分配规则（预留区 256 MiB，大于等于 2 MiB 的对象按 2 MiB 对齐）逐台建设备 | 初始 5 块时建成 25 台（与开发板相同）；现用的初始块数建得出 34 台 |

运行：在 `rk3588gpu-win` 仓库根目录下 `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost`，结果行 `pan_wddm_kmod_create_fail OK`。

没有覆盖的部分：枚举回调与 `vkCreateDevice` 本身要有内核驱动才能运行，主机上只核对它们用的判定表；这两段由下面的开发板测试第 5、6 项覆盖。

驱动版本标识的布局快照有一个主机单测 `panvk_cache_uuid`（mesa 源码 `src/panfrost/vulkan/tests/panvk_cache_uuid_test.c`，按 v10 编译，仅在 x64 上运行）。快照的写法见 [design.md 的驱动版本标识](design.md#驱动版本标识)。摘要用驱动的 `panvk_driver_build_sha` 与 Windows 种子 `PANVK_WIN_BUILD_ID_SEED` 计算。

| 项 | 输入 | 核对 |
|---|---|---|
| 快照与手写布局 | 按 v10 编出的快照；单测中手写的 x86_64 当前布局，共 189 项 | 每项的名字、偏移、尺寸与个数都相同 |
| 成员覆盖 | clang 的 `__builtin_dump_struct` 列出的 18 个结构的成员，共 164 个 | 每个成员都在快照里；元素不是标量的数组（含 typedef 的结构数组，例如 `nir_xfb_buffer_info[4]`），元素类型另列一组。标量按类型名判定：`enum`、指针与单测中列出的标量类型名，其余类型名一律要求有组 |
| 同一输入 | 手写的当前布局求两次摘要，编出的快照求一次 | 三次摘要相同 |
| 嵌套成员的改动 | 交换 `bifrost_shader_info` 的 `wait_6` 与 `wait_7`；在 `fs.untyped_color_outputs` 之后的填充字节里加一个 `bool` | 两份布局的摘要都与当前布局不同 |

运行：在 `rk3588gpu-win` 仓库根目录下 `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost`，结果行 `panvk_cache_uuid OK`。

单测输出的 `v10-only digest` 仅计入种子与 v10 一份快照，不是驱动实际的 `driver_build_sha`：驱动计入五个架构的快照。

限制：编译器没有 `__builtin_dump_struct` 时，单测不核对成员覆盖，输出一行说明。手写布局仅覆盖 v10 与 x86_64；v6、v7、v12、v13 的快照仅在驱动中计入摘要，不与手写布局比对。

着色器缓存键中的编译环境有一个主机单测 `panvk_shader_cache_key`（mesa 源码 `src/panfrost/vulkan/tests/panvk_shader_cache_key_test.c`，按 v10 编译，仅在 x64 上运行）。它在离线设备（开发板的 GPU 参数）上调用驱动注册的 `hash_state`，前六项分别以空的图形状态（计算管线的调用方式）与带渲染通道状态（图形管线的调用方式）各核对一次。规则见 [design.md 的着色器缓存键中的编译环境](design.md#着色器缓存键中的编译环境)。

| 项 | 输入 | 核对 |
|---|---|---|
| 相同特性 | 两份全部关闭的特性；物理设备支持的全部特性与它的副本 | 两两的键相同 |
| 真实组合 | 全部关闭（vkcube 建设备时不传特性）；物理设备支持的全部特性（一致性测试的缺省设备打开支持的全部特性） | 两者的键不同 |
| 影响编译的特性 | 设计中列出的 8 项，每项单独打开；从支持的全部特性中每项单独关闭 | 单独打开时的键与全部关闭时不同；单独关闭时的键与支持的全部特性时不同 |
| 不影响编译的特性 | `samplerAnisotropy`、`robustBufferAccess`、`tessellationShader`、`depthClamp`，每项单独打开 | 键与全部关闭时相同 |
| 核心配置 | `shader_present` 取开发板的 `0x50005`（开发板实测，最大核号 18）为基准；`0x40001`（最大核号 18）、`0x5`（2）、`0xf`（3）是设想值 | `0x40001` 的键与基准相同；`0x5`、`0xf` 的键与基准不同 |
| 调试开关 | `PANVK_DEBUG` 分别加上 `polygon_mode_positions`、`trace`、`nir` | 只有 `polygon_mode_positions` 改变键 |
| `RK_GS_XFB_TRACE` | 同一程序登记两次：`panvk_shader_cache_key` 不设环境变量，`panvk_shader_cache_key_xfb_trace` 设 `RK_GS_XFB_TRACE=1`（进程内只读一次，不能在进程内切换） | 空图形状态时键等于按本进程开关取值填的编译环境的散列，与开关取反时的散列不同；全部关闭与支持的全部特性各核对一次 |
| 编译环境的填法 | 每项特性单独打开；`shader_present` 取 `0x50005`、`0x40001`、`0x5`、`0xf`、`0x1`、最高位 | 每项特性落在自己的字节上、其余为 0；最大核号依次是 18、18、2、3、0、63；两个开关各在自己的字节上；驱动的特性表与本测按编译路径列的 8 项名字与偏移相同 |

运行：在 `rk3588gpu-win` 仓库根目录下 `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost`，结果行 `panvk_shader_cache_key OK` 与 `panvk_shader_cache_key_xfb_trace OK`。单测先打印一行 `supported: …`，列出物理设备对 8 项特性的支持情况，再打印一行 `RK_GS_XFB_TRACE in this process: off|on`。

着色器二进制的编译环境有一个主机单测 `panvk_shader_binary_env`（mesa 源码 `src/panfrost/vulkan/tests/panvk_shader_binary_env_test.c`，按 v10 编译，仅在 x64 上运行）。它在离线设备上把一个空的计算着色器（手写的 SPIR-V）编出来，用驱动注册的序列化与反序列化核对。离线设备没有设备内存，不能上传着色器；编译环境相同的情形因此只读到编译环境之后的 4 个字节。规则见 [design.md 的着色器二进制的编译环境](design.md#着色器二进制的编译环境)。

| 项 | 输入 | 核对 |
|---|---|---|
| 写与读 | 支持的全部特性、`0x50005`、`RK_GS_XFB_TRACE` 打开 | 占 11 个字节，读回相同；逐字节改动时报出的第一个不同字节就是改动的那个；少一个字节时读过界 |
| 写在阶段号之后 | 全部关闭与支持的全部特性两组设备各编一次 | 序列化数据的第 0 字节是计算阶段号，第 1～11 字节是编译时的编译环境 |
| 二进制一侧不同 | 二进制的 11 个字节逐个改动，核号字节改成最大核号 2 | 反序列化返回 `VK_INCOMPATIBLE_SHADER_BINARY_EXT`，不出着色器，读位置停在第 12 字节 |
| 设备一侧不同 | 逻辑设备的 8 项特性逐项取反；`shader_present` 改成 `0x5`；`PANVK_DEBUG` 加 `polygon_mode_positions` | 同上 |
| 编译环境相同 | 原样的二进制截断在编译环境之后 4 个字节 | 通过比对、往下读并读过界，不出着色器 |
| UUID 的散列输入 | `panvk_shader_compile_env_uuid_hash`：基准 `0x50005`（开发板实测）、两个开关关闭；再分别换成 `0x5`、`0x40005`、`RK_GS_XFB_TRACE` 打开、`PANVK_DEBUG` 加 `polygon_mode_positions` | 相同输入摘要相同；`0x5`（最大核号 2）与两个开关各自使摘要不同；`0x40005`（最大核号同为 18）摘要与基准相同 |

运行方法同上，结果行 `panvk_shader_binary_env OK`。序列化数据的第 1～11 字节不是编译环境时，单测只报这一处，不再运行后面各项：那时往下读的是别的数据。

## 开发板测试

1. 用 Vulkan 的通用查询确认加载器与驱动都认出了 Mali-G610。

   ```
   vulkaninfo --summary
   ```

   结果：`deviceName` 是 `Mali-G610 MC4`，`driverName` 是 `panvk`，`apiVersion` 与设备报出的版本一致。

2. 用探针查枚举的个数。

   ```
   vkmini
   ```

   结果：`RESULT devices=1 mali=1 exit=0`。`devices` 是物理设备总数，`mali` 是其中设备名带 Mali 的个数。

3. 启用内置虚拟显示器设备后再查一次。

   结果：探针输出 `devices=2 mali=2`，两个设备的属性完全相同。看 `KMTQAITYPE_ADAPTERTYPE` 的 `IndirectDisplayDevice` 位与适配器类型值（开发板实测 `type=0x342`、`IndirectDisplayDevice=1`）。停用虚拟显示器设备后回到 `devices=1 mali=1`，回归 0 失败。

4. 在没有本驱动适配器的机器上查一次。

   结果：日志有一行 `no RK3588 WDDM adapter`，物理设备数为 0，`vkEnumeratePhysicalDevices` 返回 `VK_SUCCESS`。同机其它 ICD 的物理设备仍能看到。

5. 让应用的分配回调逐次失败，查建实例、枚举、建逻辑设备的返回值。用 Vulkan 一致性测试的一条用例，离屏运行，不出画面。

   ```
   deqp-vk.exe --deqp-case=dEQP-VK.api.device_init.create_instance_device_intentional_alloc_fail.basic
   ```

   结果：`Pass`。每一轮失败的那一步返回 `VK_ERROR_OUT_OF_HOST_MEMORY`，标准错误里枚举一步的结果行是 `physical-devices-out result=-1 devices=0`；不出现 `physical-devices-out result=0 devices=0`。

6. 同一进程同时保有 34 台逻辑设备（用例开始前 2 台，用例再建 32 台）。同样离屏运行。

   ```
   deqp-vk.exe --deqp-case=dEQP-VK.api.object_management.max_concurrent.device
   ```

   结果：`Pass`，标准错误里没有 `Escape(TILER_HEAP_CREATE) inner status failed`。失败时看这一行的状态码与内核日志里 `vm: <编号> map kernel object (<字节> bytes) into the … reservation of process … failed` 一行，判断用尽的是不是内核对象的地址预留区。

7. 核对镜像重复与大偏移的硬件限制只落在豁免表列出的用例上（原因见 [design.md 的镜像重复与大偏移的硬件限制](design.md#镜像重复与大偏移的硬件限制)）。从清单取出带偏移的采样函数在三种环绕模式下的全部用例，离屏运行，不出画面：

   ```
   Select-String -Path C:\cts\20261026-173047\vk-default\glsl.txt -Pattern '^dEQP-VK\.glsl\.texture_functions\.[a-z_]*offset[a-z_]*\.(mirrored_repeat|repeat|mirrored)\.' |
     ForEach-Object { $_.Line } | Set-Content -Encoding utf8NoBOM C:\cts\texel-offset.txt
   pwsh -NoProfile -File C:\cts\run-deqp-vk.ps1 -PkgDir C:\cts\20261026-173047 -Caselist C:\cts\texel-offset.txt -Fraction 1 -Jobs 4 -WorkDir C:\cts\run-texel-offset
   ```

   结果：清单 3300 条。`results.csv` 拷回电脑后运行 `compare-baseline.ps1`，汇总里 `pass=1642`、`skipped_by_mesa=500`、`not_supported=1158`，末行 `COMPARE-BASELINE: OK (no unique failures)`。500 条 `Fail` 都在 `mirrored_repeat` 子组；`NotSupported` 是稀疏纹理用例与 `*offsetclamp` 两组。`repeat` 或 `mirrored` 子组出现失败，或 `mirrored_repeat` 子组里豁免表以外的用例失败，说明偏移的编码或采样器的设置有问题，不是这一硬件限制。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 未记录 | 启用内置虚拟显示器设备时探针报 `devices=2 mali=2`，两个适配器的属性完全相同；按适配器类型排除间接显示适配器后，停用虚拟显示器设备回到 `devices=1 mali=1`，回归 0 失败 |
| 2026-11-12 | 30.0.1112.1216 | 建设备失败按原因返回之后：CTS `api.device_init.create_instance_device_intentional_alloc_fail.basic`、`api.object_management.max_concurrent.device` 4 个进程并行与逐条单独两遍都 `Pass`（此前 `VK_ERROR_INITIALIZATION_FAILED`）。前者走到建逻辑设备一段，标准错误末尾是 `failed to allocate a pan_wddm_kmod_bo object (248 bytes from the device allocator)`，后一行写成 `panvk: out of device memory: driver-internal BO needs 0xa00000 bytes`；后者标准错误没有 `TILER_HEAP_CREATE` 失败行 |
| 2026-11-20 | 30.0.1120.4 | `vk-default` 三分之一抽样第 2、3 份里 `texture_functions` 带偏移的各组：`mirrored_repeat` 子组里在 Arm 豁免表中的 329 条全部 `Fail`，其余 147 条全部 `Pass`；另外四种环绕模式除 `NotSupported` 外 1904 条全部 `Pass`。比对脚本把 329 条失败记为 `skipped_by_mesa`。2026-11-08 的同两份结果（176 条、153 条）相同 |
| 2026-11-20 | 30.0.1120.1141 | 带偏移的采样函数在 `mirrored_repeat`、`repeat`、`mirrored` 三种环绕模式下的全部 3300 条用例单独运行：`Pass` 1642、`Fail` 500、`NotSupported` 1158，与按硬件限制推算的期望逐条一致；500 条 `Fail` 都在 `mirrored_repeat` 子组，比对脚本全部记为 `skipped_by_mesa`，末行 `COMPARE-BASELINE: OK (no unique failures)`；内核日志没有错误行 |
