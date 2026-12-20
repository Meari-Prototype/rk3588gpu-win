# 纹理屏障的测试

本文件写纹理屏障在电脑上的单测与上板时要核对的项。判定与理由见 [design.md](design.md)，入口、纯函数与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过（跨仓库契约漂移的失败与本次改动无关）；`d3d12` 套件里的 `D12-CMD-BBAR` 一行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的本项目文件 0 警告；`rk3588gpu_umd12.dll` 仅导出 `OpenAdapter12` |

`D12-CMD-BBAR`（`src/panfrost/d3d12/tests/d3d12_barrier_rules_test.c`）分两半。前半只 include `d3d12_barrier_rules.h`，不建设备；后半经 `d3d12_ddi_area_memory` 与 `d3d12_ddi_area_command_lists` 装表，设备用假后端与假运行时建出，转换的资源用提交缓冲与一张 64×64、4 级 mip、2 层、`R8G8B8A8_UNORM` 的渲染目标纹理（8 个子资源）建出。按下面的分组逐组核对。

| 分组 | 覆盖的内容 |
|---|---|
| 状态换算（逐位） | 22 个状态位逐个换算，期望值与 [design.md](design.md) 的换算表一致；期望表的位合起来等于 `D3D12_BARRIER_STATES_KNOWN`；`COMMON`（0）按全部阶段与内存读写；`GENERIC_READ` 按六个组成位取并，并集不含全部阶段与内存读写 |
| 图形状态收窄 | 九个图形状态逐个核对：阶段里没有 `ALL_COMMANDS`、访问里没有 `MEMORY_READ` 与 `MEMORY_WRITE`；`STREAM_OUT` 换成 `DRAW_INDIRECT` 与 `TRANSFORM_FEEDBACK` 两个阶段及三位变换反馈访问，不再等于全部阶段与内存读写 |
| 组合 | `COPY_DEST \| COPY_SOURCE` 与 `UNORDERED_ACCESS \| COPY_DEST` 的期望由表逐位取并 |
| 子资源判定（纯函数） | 子资源个数 0、1、8 与 `0xFFFFFFFF` 的大值；下标 0、7、8、`0xFFFFFFFE`、`0xFFFFFFFF`；拒绝时的字段、取值、原因串与 `E_INVALIDARG` |
| 纹理的转换 | 子资源 0、末个 7 与 `0xFFFFFFFF` 各录一次，掩码按状态换算（`RENDER_TARGET`→`PIXEL_SHADER_RESOURCE`）；越界 8 与 `0xFFFFFFFE` 写一行原因、后端不被调到 |
| 纹理的拆分 | `BEGIN_ONLY` 什么也不做；`END_ONLY` 按完整屏障录一次 |
| 纹理的别名与区间 | 各录一次，掩码与缓冲相同（全部阶段的内存写到读写） |
| 非建出资源的拒绝 | 句柄为空与对象没有建出各写一次原因；第二次只计数；跳过不影响后续合法的转换 |

## 逐值输入

- 资源状态位每一位各输入一遍（22 位），另输入 `COMMON`（0）、只读组合 `GENERIC_READ`（`0x1 \| 0x2 \| 0x40 \| 0x80 \| 0x200 \| 0x800`）与两组组合。
- 子资源下标 0、末个、越界（等于子资源个数）与 `0xFFFFFFFF`；另输入 `0xFFFFFFFE`。
- 屏障标志 0、1、2、3、4、5、6、8、0x10 与 0x80000000（未定取值）。
- 纹理取 64×64、4 级 mip、2 层、`R8G8B8A8_UNORM`（8 个子资源）；子资源个数另按 0、1 与 64 位的大值输入纯函数。
- 开发板上还没有收到 `pfnResourceBarrier` 的纹理实收参数（命令列表表的下标 17 此前只收缓冲），取得实收值后按原样补入用例并写"开发板实测"。

## 上板时要核对的项

- 详细开关下的转换行给出资源地址与子资源下标，与运行时的调用次序对照；`GENERIC_READ` 与图形状态的合成掩码里不再出现 `ALL_COMMANDS`。
- 每一类拒绝按原因键写第一次全文、之后计数；上板日志里同一原因出现多次时由汇总行给出次数。
- 纹理的转换只交一条全局屏障：同一段录制里连续多次转换的合成行给出项数与合成数，后端每次调用对应一条。
- 渲染到纹理再采样：渲染目标转 `PIXEL_SHADER_RESOURCE` 后由像素着色器采样，结果正确。这一项核对图形状态收窄后的阶段与访问没有漏等。
- 布局的前提：颜色附件与拷贝用 `GENERAL`，只读的 DSV 用深度（模板）只读布局。PanVK 不按布局做转换、布局只供运行时的有效性核对，因此转换只做阶段与访问的等待与冲刷；上一项的结果正确即核对这一点。
- 画面：探针不建窗口，结果由回读比对（见[探针：图形](../../testing/probe-graphics/README.md)）。
