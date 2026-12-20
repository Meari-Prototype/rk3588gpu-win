# 渲染目标绑定的测试

本文件写渲染目标绑定命令列表表项在电脑上的单测与上板时要核对的项。判定与理由见 [design.md](design.md)，入口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-RT-BIND` 一行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的本项目文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

`D12-RT-BIND`（`src/panfrost/d3d12/tests/d3d12_cmd_rt_test.c`）经 `d3d12_ddi_area_memory`、`d3d12_ddi_area_descriptors` 与 `d3d12_ddi_area_command_lists` 装表后调 `pfnOMSetRenderTargets`，与运行时同一条路径。设备、RTV 与 DSV 堆、渲染目标与深度模板纹理、视图、命令池、录制器与列表用假后端与假运行时建出；快照经 `d3d12_cmd_list_rt_targets` 只读访问器核对。按下面的分组逐组核对。

| 分组 | 覆盖的内容 |
|---|---|
| 按区填表与访问器 | `pfnOMSetRenderTargets` 装进下标 48；访问器在空指针与没有建出的列表上回空 |
| 颜色个数 | 0（解除全部）、1、8 各一遍：快照的个数与逐槽记录核对，记录经 `d3d12_texture_target_record_read` 读回对照，资源地址、该 mip 的宽高与视图句柄逐字段核对；9 写一行原因、只存前 8 个 |
| 单句柄范围 | 为真时第 i 个槽是首句柄加 i × 64：落在没写过记录的槽上的是全零记录、不写原因；为假时逐槽取数组 |
| 空槽 | 句柄为 0 的槽是全零记录，不写原因；单句柄范围的首句柄为 0 时全部为空槽 |
| 别的类型的堆 | 颜色槽的句柄在 DSV 堆里：写原因、该槽写成空；深度模板的句柄在 RTV 堆里：写原因、写成空 |
| 深度模板 | 为空解除（不写原因）；非空复制记录，只读标志的原值进 `dsv.flags` |
| 个数与数组为空的组合 | 个数大于 0 配空数组写原因、快照保持原样；个数为 0 配空数组解除全部绑定、不写原因 |
| 状态门与复位 | 已建（没有复位）、已关闭的列表拒绝并写原因、快照不动；设置之后关闭成功（关闭的全局屏障照录）；复位把快照清零 |

颜色个数按"未定、未指定"逐个输入（0、1、8、9）；`RTsSingleHandleToDescriptorRange` 真与假各一遍。开发板上还没有实收参数（桩不写参数），取得实收值后按原样补入用例并写"开发板实测"。视图的记录取自 `pfnCreateRenderTargetView` 与 `pfnCreateDepthStencilView` 写下的内容（[纹理视图的测试](../../textures/texture-views/testing.md)核对写入口径，本套件只核对复制与换算）。

## 上板时要核对的项

- 本入口不写命令缓冲、不经后端表：上板日志里本入口的调用没有后端行；详细开关下的 `render targets bound` 行给出个数、单句柄标志与深度模板有无，供与运行时的调用次序对照。
- 每一类拒绝按原因键写第一次全文、之后计数；上板日志里同一原因出现多次时由汇总行给出次数。
- 渲染通道的开合、清除与丢弃对快照的消费随各自主单上板核对（[渲染通道推断](../pass-inference/README.md)、[清除与丢弃](../clears/README.md)）。
