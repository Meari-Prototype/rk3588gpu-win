# SPIR-V 能力的测试

本文件写工作组内存降低的主机单测与开发板测试的判据要点。

## 单元测试

单测是 `src/panfrost/vulkan/tests/panvk_shared_layout_test.c`，测试名 `panvk_shared_layout`，套件 `panfrost`、`panvk`，只在 x64 主机运行。它用 `nir_builder` 建计算着色器，变量按两种布局：

- 显式布局：变量是接口类型，块内是一个 std430 的 `uint` 数组，字节数 64 与 128；两个块带或不带 `aliased_shared_memory`；
- 普通布局：`uint[16]` 与 `uint[32]`。

每个用例核对降低一次的 `info.shared_size`、两个变量的 `driver_location`、再次降低之后 `shared_size` 不变，以及共享变量在降低之后已删光。`driver_location` 在整份降低之后随变量一起消失，因此用一份克隆只跑到降类型与降 IO 两步来读。

| 用例 | 输入 | 降低一次的 `shared_size` | 两个 `driver_location` | 降低两次的 `shared_size` | 不删变量、降低两次 |
|---|---|---|---|---|---|
| 显式布局、两个别名块 | 64 与 128 字节，都带 `aliased_shared_memory` | 128 | 0、0 | 128 | 256 |
| 显式布局、两个非别名块 | 64 与 128 字节 | 192 | 0、64 | 192 | 384 |
| 普通布局 | `uint[16]` 与 `uint[32]` | 192 | 0、64 | 192 | 384 |
| 显式布局、别名块、降低前已有 16 字节 | 块 64 与 128 字节 | 144 | 16、16 | 144 | 272 |

最后一列不用断言，只用来核对单测有守卫力：把删变量一步临时去掉，第二、三、四列之外的两次降低结果应变成这一列的值，四条用例的"降低两次"断言随之失败；改回删变量一步之后恢复。

运行：

```
meson test -C <构建目录> --suite panvk panvk_shared_layout
```

通过时 `meson` 报该测试 `OK`，单测程序的末行是 `panvk_shared_layout: all checks passed`。也可以先只编这个目标再直接运行：

```
meson compile -C <构建目录> panvk_shared_layout_test
<构建目录>\src\panfrost\vulkan\tests\panvk_shared_layout_test.exe
```

已有的 `panvk_spv_to_pnir_test` 与 `panvk` 套件照旧通过，说明不带光线查询的着色器的 `shared_size` 与本改动之前逐个相同。

## 开发板测试

工作组内存的显式布局与无类型指针由本模块的探针测试运行：`vkcompute -wgexp -untyped`，切片名 `spv-caps`，判据写在本模块的 `board-checks.psd1`。探针离屏运行，不开窗口、不绘制内容，屏幕上没有可见输出。

九项与各自的前置（任一前置缺失时对应项记 `TEST <名> SKIP reason=<缺什么>`，计入 `skip`）：

| 用例 | 输入与做法 | 期望 | 前置 |
|---|---|---|---|
| `wgexp_alias32` | 别名块 `uint a[64]` 与 `float b[64]`；`a[i] = 3i+1`，屏障后按位读 `b[i]` | 输出等于 `3i+1` | 扩展与 `workgroupMemoryExplicitLayout` |
| `wgexp_alias8` | 别名块 `uint a[16]` 与 `uint8_t b[64]`；`a[i] = 0x03020100 + 0x04040404*i`，屏障后逐字节读 | 第 j 项等于 `j` | 再加 `workgroupMemoryExplicitLayout8BitAccess`、`shaderInt8` |
| `wgexp_alias16` | 别名块 `uint a[32]` 与 `uint16_t h[64]`；`a[i] = 2i \| (2i+1) << 16`，屏障后按半字读 | 第 j 项等于 `j` | 再加 `workgroupMemoryExplicitLayout16BitAccess`、`shaderInt16` |
| `wgexp_scalar` | 标量布局的 `struct { float x; vec3 v; } s[16]` 与 `uint u[64]` 别名；写 `u[k] = k`，读 `s[i].v.y` 的位 | 输出等于 `4i+2` | 再加 `workgroupMemoryExplicitLayoutScalarBlockLayout` |
| `wgexp_size` | 两个非别名块，数组长度取特化常量 `N = maxComputeSharedMemorySize / 8`，各写满 N 个字，屏障后拷进输出（2N 个字） | 前半等于 `i ^ 0x11111111`、后半等于 `i ^ 0x22222222`；两块别名时前半被覆盖 | 再加 `VK_KHR_shader_untyped_pointers`（两个非别名块要 `UntypedPointersKHR` 能力） |
| `untyped_pun` | 按 `uint` 数组寻址、按 `float` 读、乘 2 写回同一个存储缓冲 | 输入是 0.5 的整数倍时输出恰为整数 | `VK_KHR_shader_untyped_pointers` 与 `shaderUntypedPointers` |
| `untyped_ptr_chain` | `OpUntypedAccessChainKHR` 取首项，`OpUntypedPtrAccessChainKHR` 按 4 字节元素步长走 i 项，加 1 | 输出等于输入加 1（32 位回绕） | 再加 `variablePointersStorageBuffer` |
| `untyped_u8vec4` | 经无类型指针按 `u8vec4` 读，按位装回 `uint` | 输出与输入按位相同；分量的次序或位宽出错时不同 | 再加 `shaderInt8`、`storageBuffer8BitAccess` |
| `untyped_wgvar` | 工作组存储上的无类型变量（显式布局块）；`s[i] = 5i+2`，屏障后读 `s[(i+1)&63]` | 输出等于 `5((i+1)&63)+2` | 再加 `VK_KHR_workgroup_memory_explicit_layout` |

期望值由探针在主机上按小端算出，不写死。两组都选中时实例与设备按 Vulkan 1.3 建（着色器是 SPIR-V 1.6）；低于 1.3 时整组记 SKIP。

`wgexp_size` 的数组长度是特化常量 `N = maxComputeSharedMemorySize / 8`，由探针按设备的实际大小算出后作为特化常量传入。mesa 的 SPIR-V 前端先把 `VkSpecializationInfo` 的值折进常量（`vtn_constants.c` 的 `spec_constant_decoration_cb`、`spirv_to_nir.c` 的 `OpTypeArray`），再按该常量建数组类型，所以 `N` 随设备的 `maxComputeSharedMemorySize` 变，与着色器里的缺省值无关。设备的大小不能被 8 整除时两块合计 `N × 8` 字节，不超过 `maxComputeSharedMemorySize`；只有小于 8 字节（`N` 为 0）时本项记 SKIP。

判据要点：

- 结果行 `RESULT pass=12 fail=0 skip=0 exit=0`（缺省三项加本项九项）；每项一条 `TEST <名> PASS`，没有 `FAIL` 或 `SKIP`。
- `skip=0` 的前提是物理设备已报出 `VK_KHR_workgroup_memory_explicit_layout` 与 `VK_KHR_shader_untyped_pointers` 及相应特性位；未报出时对应项写 `SKIP reason=<缺哪一项>`，这时判据不成立。
- 切片不可见（服务会话、`Visible = 'none'`），不在屏幕上绘制内容。
- 内核日志不出现页错误与 `CS_FATAL`。

显式布局在驱动一侧的排布由主机单测覆盖；开发板上的探针核对的是同一条路径在设备上算出的结果与主机一致（别名的两种视图读到同一份数据、两个非别名块互不覆盖）。

## 判据汇总

本表列出本模块的验收范围与通过条件：`源码` 行列出本模块涉及的代码路径，`L2` 在本机运行对应命令核对末行，`切片` 在开发板上运行 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module VK-CMD-SPV:spv-caps`（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/panfrost/vulkan/panvk_nir_lower_shared.c`、`mesa:src/panfrost/vulkan/panvk_nir_lower_shared.h` | — |
| `unit` | L2 | `pwsh -NoProfile -File mesa/build.ps1 -D3d12 -Arch x64 -Src {mesa-src} -BuildDir {mesa-build-x64} -Test -Suites panvk` | `^meson test 退出码 0（` |
| `spv-caps` | 切片 | `VK-CMD-SPV:spv-caps` | — |

- `code` 取 [README.md](README.md)"代码位置"表里只属于本模块的两个文件（不含单测）。`panvk_vX_shader.c` 里两次降低的调用点与别的模块的代码在同一个文件里；`panvk_nir_lower_ray_queries.c` 与 `panvk_nir_lower_mesh.c` 是光线查询与网格着色的降低；其余三个是上游文件。这些文件都不写进 `code`：写进去之后，别的模块改动它们也会让本模块的读数变旧。
- `unit` 在 `{mesa-build-x64}`（D3D12 档 x64 构建目录）里运行整个 `panvk` 套件，`panvk_shared_layout` 是其中一项；套件里别的单测失败时这一项同样不通过。经 `mesa/build.ps1` 运行，测试程序先按当前源码重编；上面"单元测试"一节直接运行的测试程序可能是旧的。
- `spv-caps` 是判据文件里唯一的切片，覆盖"开发板测试"一节的九项与缺省三项，arm64 与 x64 两个架构的探针各运行一次。
