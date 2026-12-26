# 图像互通的测试

本文件写图像互通在电脑上的检查与验证记录。修饰符路线、失败收尾与子资源口径见 [design.md](design.md)，后端表五项的参数与返回值见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 子项目齐全 | `pwsh -NoProfile -File <主仓库根>\mesa\tools\d3d12-subprojects.ps1 -Src <mesa 工作树> -Check` | 末行 `subprojects ok`，退出码 0 |
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；`Fail: 0`，`Ok` 与条数不比基线少；`D12-PVK-DEV` 一组 `OK` |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |
| 改动的编译单元 0 警告 | 用 `ninja -t commands` 取原命令，末尾加 `/WX` 另编到 `tmp\` | 每个编译单元退出码 0、`warning:` 行数 0 |

- 构建档本身是 `warning_level=1`、`werror=False`，构建日志里没有 warning 不等于 0 警告，因此新建与改动的单元按最后一行另编一遍。
- 扩展用途一支（资源格式缺用途所需的特性时加 `VK_IMAGE_CREATE_EXTENDED_USAGE_BIT`，见 [reference.md](reference.md) 的"可转换格式表与格式列表"）没有单测走到：在 v10 的 PanVK 上找不到这样的资源格式。D3D12 每个可互转格式族的资源代表与族内视图格式，在 `src/panfrost/lib/pan_format.c` 里的采样、渲染目标、存储与深度模板四个绑定位都相同（例如 `R10G10B10A2_UNORM` 与 `_UINT`、`B8G8R8A8_UNORM` 与 `_SRGB`、`R8G8B8A8_UNORM` 与 `_SRGB` 都带存储位），PanVK 的格式特性按这四个位给出（`panvk_physical_device.c` 的 `get_image_plane_format_features`），线性与最优 tiling 相同；块压缩族同族成员的支持也相同。单测因此只核对"不加"的情形：PanVK 对 `VK_FORMAT_R8G8B8A8_UNORM` 与 `VK_FORMAT_R8G8B8A8_SRGB` 都报存储特性，带 UAV、可转换格式表给 `R8G8B8A8_UNORM` 的 `R8G8B8A8_UNORM_SRGB` 资源能查询与建立；加这一位的一支没有覆盖。
- 本模块没有纯函数单测：大小、对齐、修饰符与子资源布局都由 PanVK 的 `panvk_image_init` 决定，要真设备或假 kmod 设备。前端适配的换算与返回码折算由 `D12-PVK-DEV` 的纹理用例在假 kmod 设备上核对。

## 纹理用例覆盖什么

`D12-PVK-DEV`（`src/panfrost/d3d12/tests/d3d12_texture_panvk_cases.c`）在内部逻辑设备建成之后、拆逻辑设备之前运行，分三部分：

- PanVK 一侧：导入一块内存，建一维、二维数组、三维、立方、15 级 mip、4 采样、`D24S8`、线性与去 AFBC 掩码各一个，绑在偏移 0 与 64 KiB；查询与建立的大小相同，布局类别、平面数与子资源偏移、行距、AFBC 头部区间逐项核对；`D24S8` 的模板平面另核子资源落在图像大小之内；全部类别掩码的几种，查询交回的大小与对齐与 PanVK 的 `panvk_GetDeviceImageMemoryRequirements` 相同；BC1 在假 kmod 设备上判不可建（假 `DEV_QUERY` 应答的 `texture_features` 全 0）；日志计数清零后，先让仅线性掩码的 BC1 与 4 采样查询判不可建，再让全部类别掩码的 BC1 与宽 1048576 的查询判不可建，核对格式与上限两类计数各为 1、仅线性的两类各为 1，即仅线性的失败不占其余掩码第一次写原因的机会；参数为空、掩码不是标准取值、下标越界、偏移加大小超过内存对象各拒一次。
- 真后端表：把建图像参数交给 `d3d12_device_backend_panvk` 的四个图像入口，经 `d3d12_texture_panvk.c` 换成 `VkImageCreateInfo` 后建立。核对二维颜色图的查询与建立、子资源与销毁；无类型 `R8G8B8A8_TYPELESS` 的族表换成格式列表后能建出；三维的深度折进 `extent.depth`、层数为 1（按同一描述直接查询一次，两次的大小相同）；`D24S8` 的平面数为 2、模板平面的子资源可读；参数为空、格式没有 Vulkan 对应项、资源类型为缓冲、逻辑设备缺席四个拒绝。格式能力一项按 `R8G8B8A8_UNORM`、`D24_UNORM_S8_UINT`、`BC1_UNORM`、`R32_UINT`、`R32G32B32A32_FLOAT` 与 `PIPE_FORMAT_NONE` 核对三组特性位与采样数掩码（本机是 v10，没有 2 采样）。
- 假后端：把五项交给 `d3d12_fake_backend_image.c` 的假实现，核对建图像参数（类型、pipe 格式、宽高、深或层、mip、采样数、用途位、建立标志位、布局类别掩码、可转换格式表）逐项原样到达后端，查询交回的大小与对齐复制进前端的结构，建立交回的图像与地址，子资源的下标，以及一次建立失败的返回码与输出不写；格式能力一项核 pipe 格式原样到达后端、四组量按 setter 的取值复制进前端的结构，输出为空时拒绝。

## 开发板上的检查

核心级设备上运行时一侧拒绝纹理描述，驱动收不到，这一档只核对建设备路径不受本模块影响；不设等级开关（缺省上限 11_0）或设 `RK_D3D12_LEVEL=11_0` 时纹理入口实收参数，按下面第 2 条核对纹理建成行：

1. `RK_D3D12=1 RK_D3D12_LEVEL=core d3d12probe -tex` 的纹理子测试打 `SKIP` 与等级，末行 `RESULT` 照现有格式。
2. 不设等级开关（缺省上限 11_0）或设 `RK_D3D12_LEVEL=11_0` 时设备建成，`-tex` 的各子测试判据见[探针：图形](../../testing/probe-graphics/README.md)；纹理建成行的布局类别、大小与对齐与探针打印的分配信息相符。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-11 | —（未上板） | 加入后端表纹理四项、前端适配与假后端四项之后：x64 单测 176 条、`Ok: 175`、`Fail: 0`、`Skipped: 1`，退出码 0；`D12-PVK-DEV` 的纹理用例全过（PanVK 一侧的九种图像与后端表的两张经真后端表走一遍、假后端的参数与失败注入）。`d3d12_texture_panvk.c`、`d3d12_device_panvk.c`、`d3d12_fake_backend.c` 与 `d3d12_texture_panvk_cases.c` 按原命令加 `/WX` 另编（x64 与 ARM64 的前两项各一次）：退出码 0、`warning:` 0 行。ARM64 的 `-D3d12` 档构建退出码 0，`rk3588gpu_umd12.dll` 19,447,296 字节（基线 19,436,032，+11,264），仍只导出 `OpenAdapter12`。 |
| 2026-11-29 | 30.0.1129.255 | 整合探针通过：D3D12 十组回归中 `indir`、`pred`、`draw`、`input`、`qry`、`gts`、`gsh`、`compute`、`cmd` 九组在基线中通过的项都通过，`ebar` `RESULT pass=14 fail=0`；`-draw` `RESULT pass=40 fail=0`，`-adv` `RESULT pass=10 fail=0`。本模块没有单独的开发板项 |
