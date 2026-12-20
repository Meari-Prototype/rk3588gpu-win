# 缓冲 UAV 清除的测试

本文件写两个命令列表表项与判定规则在电脑上的单测、上板时要核对的项。规则见 [design.md](design.md)，入口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-CMD-UCLR (rules)` 与 `D12-CMD-UCLR (command)` 两行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的本项目文件 0 警告（构建档不开 `/WX`，按 `ninja -t commands` 取原命令加 `/W4 /WX` 另编改动的单元）；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

`D12-CMD-UCLR (rules)`（`src/panfrost/d3d12/tests/d3d12_uav_clear_rules_test.c`）只 include 规则头，不建设备。`D12-CMD-UCLR (command)`（`src/panfrost/d3d12/tests/d3d12_cmd_clear_test.c`）经 `d3d12_ddi_area_memory`、`d3d12_ddi_area_descriptors` 与 `d3d12_ddi_area_command_lists` 装好三区，设备、缓冲、描述符堆、命令池与两个清除表项都走与运行时相同的入口，后端换成假后端。

| 分组 | 覆盖的内容 |
|---|---|
| 按区填表 | 命令列表表的下标 5、6 指向本模块的两个入口 |
| 填充路径 | 原始 R32 视图、结构化 16 字节步长、类型化 `R32_UINT`、类型化 `R32_FLOAT`、类型化 `R9G9B9E5_SHAREDEXP`（首元素 2，值 `0xaabbccdd、1、2、3` 打包成 `0x180802dd`）各一次：后端收到的缓冲、偏移（含首元素的字节偏移）、长度与图案逐个核对 |
| 内部计算着色器路径 | `R32G32_FLOAT`（两个字不同）与 `R32G32B32_FLOAT`（三个字不同）各一次，类型化 `R16_UINT`（2 字节元素、首元素 1，视图起点不在 4 字节边界上）的整视图一次：绑定内部着色器、推常量 12 个双字、派发一次，组数按字数算；之后重绑的记账清空 |
| 浮点清除的拒绝 | 原始与结构化视图（没有格式）、纯整数格式（`R32_UINT`）各写一行原因、不录命令；同一会话里的两个不同原因各写一行（两次调用之间不复位日志） |
| 句柄与视图的拒绝 | CPU 句柄为空、句柄不在任何堆里、SRV 的描述符、没有写过的描述符与写入空描述符的视图（视图参数全零，类别 `NONE`）各写一行原因、不录命令；纹理维度的 UAV 视图的类别是 `D3D12_DESCRIPTOR_VIEW_UAV_TEXTURE`，按类别分派到纹理 UAV 清除，不在这里写拒绝行 |
| 资源 | 视图的元素窗口越过小缓冲的 `Width`、空资源句柄、没有建出的资源、矩形个数非 0 而指针为空各写一行原因、不录命令 |
| 矩形 | 两个矩形各录一次；`Right` 越过元素个数时按元素个数截断、填 16 字节；`Left` 不小于元素个数时什么也不录；负的 `Left` 只跳过该项 |
| 状态门 | 已建（没有复位）与已关闭的列表拒绝，后端不被调到 |
| 派发重绑 | 派发一次绑定应用的着色器，内部着色器清除之后的下一次派发重新绑定并重传根参数 |

`D12-CMD-UCLR (rules)` 另核：每一类拒绝交出的类别（`err.code`）；两个计划函数收视图起点（`R8_UINT` 首元素 1 的整视图走内部着色器、同一视图 3～7 的矩形在资源里是 4～8 走填充、`R32G32_UINT` 首元素 1 的矩形相位为 0、视图起点加矩形偏移回绕被拒）；`R9G9B9E5_SHAREDEXP` 的四个值按 9/9/9/5 打包（全 1 为 `0xffffffff`，`0x1ff、0、0、0x3f` 为 `0xf80001ff`）。

输入说明：开发板上还没有 UAV 清除的实收参数（桩不写参数），视图参数按描述符堆写入的内容原样输入（三种 UAV 视图的类别、格式、标志、元素字节数、首元素、元素个数），四个值取几个位模式。取得实收值后按原样补入用例并写"开发板实测"。

## 上板时要核对的项

- 探针 `-compute` 的 `compute_clear` 子测试：原始 UAV 的 `ClearUnorderedAccessViewUint`、类型化 `R32_UINT` 与 `R16G16B16A16_UINT`（后者走内部计算着色器）、`R32_FLOAT` 的浮点清除，各带一个矩形再做一次，执行后读回核对。
- 详细日志（`RK_D3D12_VERBOSE=1`）里填充与内部着色器两条路径的录制行：偏移、长度、图案、字数与实际视图参数一致；内部着色器之后的下一次派发写出重绑。
- 每一类拒绝写出的对象、字段与取值；同一原因只写第一次，之后由汇总行给出次数。
