# 多重采样解析的测试

本文件写多重采样解析在电脑上的单测与上板时要核对的项。判定次序与理由见 [design.md](design.md)，表项与日志行见 [reference.md](reference.md)。

## 电脑上的检查

三组单测都只在 x64 构建目录里编译与运行（`src/panfrost/d3d12/tests/meson.build` 的测试块只在 x86_64 主机上生效）。

1. 编译三个测试目标（在主仓库工作树下运行；`<mesa 工作树>` 是 mesa 源码树，`<构建目录>` 是 x64 构建目录）：

   ```
   pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -DriverDir driver -Target "d3d12_resolve_rules_test d3d12_cmd_resolve_test d3d12_panvk_device_test"
   ```

2. 运行规则单测：

   ```
   & "<构建目录>\src\panfrost\d3d12\tests\d3d12_resolve_rules_test.exe"
   ```

   结果：末行 `d3d12_resolve_rules_test: PASS (0 checks failed)`，退出码 0。
3. 运行入口单测：

   ```
   & "<构建目录>\src\panfrost\d3d12\tests\d3d12_cmd_resolve_test.exe"
   ```

   结果：末行 `d3d12_cmd_resolve_test: PASS (0 checks failed)`，退出码 0。
4. 运行 PanVK 一侧与后端表的单测：

   ```
   & "<构建目录>\src\panfrost\d3d12\tests\d3d12_panvk_device_test.exe"
   ```

   结果：输出里有 `-- D12-RT-RSLV resolve image (PanVK side) --`、`-- D12-RT-RSLV backend table (panvk) --` 与 `-- D12-RT-RSLV backend table (fake) --` 三段，末行 `RESULT PASS`，退出码 0。

失败行的格式：前两个程序是 `FAIL <行号>: <断言>`，第三个程序是 `  FAIL <说明>`。

### D12-RT-RSLV (rules)

`src/panfrost/d3d12/tests/d3d12_resolve_rules_test.c` 只包含 `d3d12_resolve_rules.h`，逐值输入纯函数。样本资源都是 64×64、1 级 mip、1 层的二维纹理（4 采样一族与单采样一族），另有 32×32 的单采样纹理、2 级 mip 3 层的单采样纹理、三维纹理、sRGB、无类型、BGRA、整数与 `D24_UNORM_S8_UINT` 深度模板纹理。

| 分组 | 覆盖的内容 |
|---|---|
| 三种方式 | `AVERAGE`、`MIN`、`MAX` 的计划；第一条核对解析区域的全部字段 |
| 表外方式与维度 | 采样器反馈的两种方式、表外的 6 与 `0xFFFFFFFF` 各拒一次；三维纹理拒绝 |
| 子资源 | 两端下标越界；两端平面不同 |
| 采样数 | 源单采样、目的多采样、`DECOMPRESS` 两端不等三种组合 |
| `Format` | `UNKNOWN`、无类型母格式、不同族 |
| 整数与模板 | 整数格式的 `AVERAGE` 拒绝、`MIN` 接受；深度模板资源的深度平面与模板平面（模板一面取方式、另一面取 `SAMPLE_ZERO`） |
| sRGB 两个方向 | 源 sRGB、`Format` 线性时置 `SKIP_TRANSFER_FUNCTION`；源线性、`Format` sRGB 时置 `linear_srgb`；两端一致时两者都不置 |
| 源矩形 | 换算出偏移与宽高；负坐标、空矩形与越界三种拒绝 |
| 尺寸与目的区间 | `whole` 一路两端尺寸不同拒绝；目的坐标越界与回绕拒绝；非 0 mip 的区域 |
| `DECOMPRESS` | 同一资源同一子资源且对齐时什么也不录；其余按拷贝并核对拷贝区域 |
| 原因短语 | 13 个短语与表外值的 `unknown` 逐个核对 |

方式按头文件的 0～5 与表外的 6、`0xFFFFFFFF` 逐个输入。开发板上还没有收到这两个表项的实收参数，取得实收值后按原样补入用例并写"开发板实测"。

### D12-RT-RSLV

`src/panfrost/d3d12/tests/d3d12_cmd_resolve_test.c` 经 `d3d12_ddi_area_command_lists` 装表后调两个表项，与运行时同一条路。设备、纹理、命令池、录制器与列表用假后端与假运行时建出；适配器用假运行时打开，经 `pfnFillDDITable` 记下命令列表表。

| 用例 | 覆盖的内容 |
|---|---|
| 1. 按区填表 | 两个表项装进下标 14 与 54 |
| 2. `AVERAGE` | 4 采样整子资源解析进单采样：假后端收到的两个图像、区域逐字段、方式 0x2、模板方式与转换位逐项核对；关键行有入口名 |
| 3. `MIN` 带源矩形 | 矩形 (8,8)-(40,24) 解析到目的 (4,4)，方式 0x4 |
| 4. `MAX` 与深度平面 | `D24_UNORM_S8_UINT` 的平面 0：方式 0x8、模板方式 0 |
| 5. `MIN` 与模板平面 | 平面 1：一面取 `SAMPLE_ZERO`（0x1）、模板面取 `MIN`（0x4） |
| 6. `DECOMPRESS` 原地 | 同一资源同一子资源：什么也不录，不写拒绝行 |
| 7. `DECOMPRESS` 拷贝 | 同一资源不同位置：录一个 `copy_image` 区域 |
| 8. 采样器反馈方式 | 写原因、跳过，列表仍在录制态 |
| 9. 格式不同族 | `B8G8R8A8_UNORM` 对 `R8G8B8A8_UNORM`：写原因、跳过 |
| 10. 子资源越界 | 源只有 1 层 1 级，子资源 1 写原因、跳过 |
| 11. 目的句柄为空 | 写原因、跳过 |
| 12. 源资源没有建出 | 写原因、跳过 |
| 13. 渲染通道 | 开着的通道在解析之前结束（经公共解析） |
| 14. 后端失败 | 写原因、报告一次、进入出错态 |
| 15. 状态门 | 已关闭的列表被公共解析拒绝 |
| 16. 生命周期 | 全部对象拆掉之后分配数回到基线 |

### D12-PVK-DEV 里的两段

`src/panfrost/d3d12/tests/d3d12_draw_panvk_cases.c` 的两组用例随 `D12-PVK-DEV`（`d3d12_panvk_device_test.exe`）运行，在假 kmod 设备建出的内部逻辑设备上执行。

| 用例组 | 覆盖的内容 |
|---|---|
| `resolve_image_cases`（PanVK 一侧） | 4 采样 `R8G8B8A8_UNORM` 解析到单采样图像：不挂方式结构、`AVERAGE`、`MIN`、`MAX`、`SAMPLE_ZERO` 加 `SKIP_TRANSFER_FUNCTION` 各录一次，整数格式取 `MIN` 录一次；拒绝 11 种不合法参数：空 `info`、空目的图像、未定义布局、区域数 0、两端 aspect 不同、源层数 0、单采样源、多采样目的、未知方式、打开转换位、整数格式取平均。拒绝发生在录命令之前，同一张命令缓冲随后正常结束 |
| `resolve_backend_cases`（后端表） | 真后端表：前端结构换成 `VkResolveImageInfo2` 挂 `VkResolveImageModeInfoKHR`，`AVERAGE` 与 `MAX` 各录成功一次；设备与内部逻辑设备缺席各拒一次；区域为空由转接拒绝；源层数 0 由 PanVK 一侧拒绝；命令缓冲随后正常结束。假后端表：两个图像、区域的 11 个字段、两种方式与转换位原样到达，注入失败与空区域各记一条 |

`vk_meta` 的深度模板解析在电脑上没有运行：电脑上只核对了前端的换算与假后端收到的参数（上面 `D12-RT-RSLV` 的用例 4、5）。

## 上板时要核对的项

探针的 `-draw` 组（[图形探针](../../testing/probe-graphics/README.md)）里，`draw_resolve` 只做整张解析（`ResolveSubresource`），`draw_resolve_region` 做颜色区域解析与深度模板的 `MIN`、`MAX` 解析（都经 `ResolveSubresourceRegion`），后者在可编程采样位置层级低于 1 的设备上打 `SKIP`。

1. 解析与丢弃的子测试。运行下面的命令（无可见画面：离屏，读回比对）：

   ```
   $env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -draw
   ```

   判据：`draw_resolve`、`draw_discard` 两行 `PASS`，`draw_resolve` 的 `stage=color` 一行 `removed=0x00000000`；`draw_resolve_region` 一行 `SKIP`，原因含 `reason=ProgrammableSamplePositionsTier=0`；末行 `RESULT` 的 fail 为 0；`draw_clear` 仍 `PASS`。驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log` 里第一次出现的关键行有 `pfnResourceResolveSubresource: command list` 与 `pfnDiscardResource: command list`（[清除与丢弃的参考](../clears/reference.md)），没有 `pfnResourceResolveSubresourceRegion` 行。
2. 深度模板一路（`ResolveSubresourceRegion` 对 `D24_UNORM_S8_UINT` 的 `MIN`、`MAX`）在本硬件上不可达：本适配器报可编程采样位置层级 0，运行时不允许应用调用 `ResolveSubresourceRegion`。由第 1 条 `draw_resolve_region` 的 `SKIP` 行代替，`vk_meta` 的深度模板解析在开发板上不运行。层级不低于 1 的适配器上的判据：设备未移除，读回值在两个样本的最小值与最大值之间。
