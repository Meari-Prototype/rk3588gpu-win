# 渲染通道推断的测试

本文件写渲染通道推断在电脑上的单测与上板时要核对的项。判定与理由见 [design.md](design.md)，入口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 子项目齐全 | `pwsh -NoProfile -File <主仓库根>\mesa\tools\d3d12-subprojects.ps1 -Src mesa\src\<mesa 版本目录> -Check` | 末行 `subprojects ok` |
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\<mesa 版本目录> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过（跨仓库契约漂移的失败与本次改动无关）；`d3d12` 套件里的 `D12-RT-PASS` 一行 `OK`，条数不比基线少 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src mesa\src\<mesa 版本目录> -BuildDir <构建目录>` | 退出码 0；新建与改动的本项目文件按原命令加 `/WX` 另编 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

`D12-RT-PASS`（`src/panfrost/d3d12/tests/d3d12_cmd_pass_test.c`）经 `d3d12_ddi_area_memory`、`d3d12_ddi_area_descriptors`、`d3d12_ddi_area_command_lists` 与 `d3d12_ddi_area_queries` 装表后走与运行时同一条路：绑定经 `pfnOMSetRenderTargets` 存进命令列表，结束经两个公共解析、真表项 `pfnEndQuery` 与真表项 `pfnCloseCommandList`，开通道请求经 `d3d12_cmd_list_pass_rw` 取状态后调 `d3d12_cmd_pass_open_for_binding`。设备、RTV 与 DSV 堆、渲染目标与两张深度模板纹理（D24_UNORM_S8_UINT 与 D32_FLOAT）、视图、时间戳查询堆、命令池、录制器与列表用假后端与假运行时建出；后端的收与交经假后端的绘制与命令记录核对。按下面的分组逐组核对。

| 分组 | 覆盖的内容 |
|---|---|
| 访问器 | `d3d12_cmd_list_pass_rw` 在空指针与没有建出的列表上回空；建出后通道未开（`open` 假、快照为空） |
| 连续两次开通道请求 | 绑定一个颜色槽后连开两次：假后端只收到一次 `draw:begin_rendering`；渲染参数逐字段核对（视图、加载 `LOAD`、区域取该 mip 尺寸、层数取附件层数、命令缓冲是取用时交回的那一个） |
| 同一绑定再设不结束 | 同样的 `OMSetRenderTargets` 再设一次（快照整份重写、记录逐字节相同）：开通道请求回真，后端没有新的开与结束 |
| 换绑定后下一次开 | 换槽（记录不同）：后端按次序收到 `draw:end_rendering`、`draw:begin_rendering`；新快照记下换过的绑定，再开一次不动 |
| 渲染区域与层数 | 三个槽分别绑 mip 0、1、2 的视图：区域 16×16、层数 1；两层的视图单独绑：层数 2；两层的视图与一层的视图同绑：层数取 1 |
| 深度模板的平面 | D24_UNORM_S8_UINT 两面都挂、只读标志进两面；D32_FLOAT 只挂深度一面；解除后两面都不挂、视图为空 |
| 没有附件取上限 | 没有绑定过（快照为空）与解除全部绑定（个数为 0）两路：颜色个数 0、两面不挂、区域 16384×16384、层数 256 |
| 绘制一侧无附件通道的层数 | 纯判定 `d3d12_cmd_pass_draw_layer_count`：空快照配不写层号的管线为 1、配写层号的为 256；有附件时两种都取附件层数 1。经 `d3d12_cmd_pass_open_for_draw`：开发板实测的无附件通道（颜色槽 0、深度模板 0、单采样、视图掩码 0）配不写层号的管线开 1 层、区域 16384×16384，同一管线再画不动；换成写层号的管线先结束再开 256 层，换回再开 1 层；不带管线的开通道请求不动开着的通道；有附件时层数不随管线变、不重开 |
| 显式通道的层数 | 开发板实测的无附件形状（颜色槽 0、深度模板 0、单采样、视图掩码 0）：`d3d12_cmd_pass_open_explicit` 开 1 层、区域 16384×16384；不写层号的绘制不重开；写层号的绘制结束再开 256 层，`explicit_open` 仍为真、两面不挂、`forced` 不变，写一行 `reopened on layers 1 -> 256`，同一管线再画不动；换回不写层号的绘制再重开为 1 层（`256 -> 1`）。有一个 6 层颜色附件时开 6 层，写层号与否都不重开、没有重开行 |
| 各结束一次 | 开通道后逐一经两个公共解析（入口名 `pfnCopyBufferRegion`、`pfnResourceBarrier`、`pfnDispatch`、`pfnWriteBufferImmediate`、`pfnEndQuery`）回真：每次恰好多一条 `draw:end_rendering`、通道记为已关、交出的设备与命令缓冲正确；`pfnEndQuery` 与关闭经真表项再核一遍（后端收到 `cmd:write_timestamp`、`cmd:barrier`，关闭后命令缓冲结束、列表已关闭） |
| 复位视为已关 | 关闭收尾结束一次、复位后开通道请求收到新的开始（后端共两次开、一次结束）；`d3d12_cmd_pass_reset` 把开着的状态收掉、快照清内容、指针保留 |
| 后端开失败 | 注入一次 `draw:begin_rendering` 失败：开通道请求回假、列表进入出错态、`pfnSetCommandListErrorCb` 报一次注入的 `HRESULT`、通道保持已关；出错态的关闭不再报、不录屏障、命令缓冲仍结束 |
| 待清 | 两条纯判定（同一视图、子资源重叠，含空指针与空记录）；推迟不开通道、通道未开；同一视图合并（颜色换新值、深度模板按面并成一项）；不重叠再记一项；重叠先兑现旧的（开只含该视图、`LOAD_OP_CLEAR` 的小通道随即结束，参数与两种清除开小通道的逐字段相同）；兑现全部按记下的次序；表满（16 项）全部兑现再记新的；开着的通道与推迟的清除重叠先结束、不重叠不动（兑现时先结束开着的通道）；兑现失败进出错态、表清空；复位只清个数不释放；空指针的丢弃不崩溃；没有待清时不调后端、开着通道也不结束 |
| 待清并入与兑现的时机 | 同一视图且覆盖整个渲染区域与全部层的并入成 `LOAD_OP_CLEAR` 的开通道（颜色槽与深度模板两面并入后没有小通道、表清空）；尺寸不合（绑两个槽把区域缩小）与只读面的重叠项先兑现成只含该视图的小通道再按 `LOAD` 开新通道；不重叠的留在表里、开通道不带它；公共解析在结束通道之后兑现全部待清；关闭在全屏障之前兑现（小通道的结束落在 `cmd:barrier` 之前）；并入之后开通道失败表已清、进入出错态、出错态的关闭不再录屏障 |
| 立即清除之前兑现重叠的待清 | 纯判定 `d3d12_cmd_pass_pending_overlaps` 的五种输入（同一视图同一面重叠；不同资源、不同 mip 不重叠；深度对模板不重叠、深度对深度加模板重叠；空记录不重叠）。经真表项 `pfnClearRenderTargetView`、`pfnClearDepthStencilView` 录制：开发板实测的 `draw_clear` 次序（64×64 视图、mip 0、层 0 起 1 层整张清底色，再清 (8,8)～(24,24) 与 (40,40)～(56,56) 两个矩形）先兑现整视图清除（`LOAD_OP_CLEAR` 的小通道）再按 `LOAD` 开小通道清矩形，挂起数归 0，`executed before an immediate clear` 行早于矩形清除行；矩形清除落在另一资源或同一资源的另一 mip 上时挂起项留在表里；DSV 只挂深度、矩形只清模板时深度仍挂起，深度与模板一起清时先兑现深度；挂起后开渲染通道照旧并入成 `LOAD_OP_CLEAR`、没有先兑现的行；先兑现时后端开通道失败列表进出错态、表清空、矩形清除不再录 |
| 通道结束后的附件写入屏障 | 纯判定 `d3d12_cmd_pass_end_sync_masks`：空指针、无附件与只有空槽不录；只有颜色（含第 1 槽为空、第 2 槽有视图）、只有深度模板、两者都有三种的掩码逐位核对。开发板实测的次序（D3D9On12 深度偏移相：`ClearDepthStencilView` 清深度与模板、带开发板实测的矩形 (0,0)～(256,256)，按 64×64 的 mip 求交后覆盖整幅，随后按同一 DSV 绘制，两者之间没有应用屏障）：清除的 `LOAD` 小通道结束后立刻多一条 `cmd:barrier`（阶段 `0x300`，访问 `0x400` → `0x600`），之后的开通道请求不再录屏障、深度以 `LOAD` 预载；绘制的通道结束后再一条（阶段 `0x700`，访问 `0x500` → `0x780`）；无附件的通道结束不录；注入 `cmd_barrier` 返回 `E_OUTOFMEMORY` 时 `d3d12_cmd_pass_end` 回假、通道已关、列表进出错态、报一次，原因行写出掩码 |

输入取自真表项与真结构：绑定的记录来自 `pfnCreateRenderTargetView` 与 `pfnCreateDepthStencilView` 写下的 56 字节载荷（D3D12 的渲染目标槽位 0～8，本套件用到 1、2 与 3 个槽位；DSV 格式 D24_UNORM_S8_UINT 与 D32_FLOAT 覆盖两平面与单平面两类；只读标志 0 与 3）。待清项由用例拼装：真记录经 `d3d12_texture_target_record_read` 读回，深度模板的两面分两次推迟核对按面合并；另有一组互不重叠的手写记录（视图与资源地址是合成值）用于表满。"立即清除之前兑现重叠的待清"一组按开发板实测输入：探针 `draw_clear` 的视图（64×64、mip 0、层 0 起 1 层、面 0x1）、底色（0、0.25、0.5、1）与两个矩形，用例里写"开发板实测"。其余分组在开发板上还没有实收参数，取得实收值后按原样补入用例并写"开发板实测"。

## 上板时要核对的项

- 通道的开与关只在详细开关下写：上板日志的详细开关轮里，绘制之前有 `rendering pass opened` 行、拷贝与派发等入口之前有 `rendering pass ended` 行，两者的次序与录制序对照。
- 每一类失败按原因键写第一次全文、之后计数；上板日志里同一原因出现多次时由汇总行给出次数。
- 通道结束后的附件写入屏障：详细开关轮里，每条有附件的 `rendering pass ended` 行之后紧跟一条 `attachment writes ordered before the next pass` 行，在下一条 `rendering pass opened` 之前。
- 通道里不出现拷贝、派发、屏障、立即写入与时间戳：上板日志里这些入口的关键行之前必有结束行（用户态日志按次序读）。
- 清除并入：打开详细开关（`$env:RK_D3D12_VERBOSE='1'`，或在日志目录 `C:\rock5t\tmp\` 下放一个 `rk_d3d12_verbose.txt`）运行一遍 `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -draw`（无可见画面：离屏，读回比对）。判据：日志里 `draw_clear` 子测试的"清除之后第一次绘制"开的通道带 `LOAD_OP_CLEAR`：详细行 `deferred clear of view ... merged into the pass` 出现，且在它之前没有该视图的 `executed with a single-attachment pass`。
- 立即清除之前兑现重叠的待清：同一详细开关轮里，`draw_clear` 一段先有 `executed before an immediate clear of the same subresources` 一行，再有两条 `cleared with a single-attachment pass: 1 rect(s)` 行；探针输出 `TEST draw_clear` 通过。
- 待清的兑现开的小通道在公共解析的关键行之前：被清的子资源被拷贝等命令读写时，兑现的 `executed with a single-attachment pass` 行与它的小通道开合落在该命令的关键行之前。
- 开失败（`pass begin backend failed`）只应在设备异常时出现：出现即查用户态驱动日志里 PanVK 一侧的原因行。
- 挂载的附件面与视图的 aspect 一致：深度模板两侧的挂载行（PanVK 一侧的建渲染状态）与 DSV 格式对照。
- 无附件通道的层数：`$env:RK_D3D12=1; $env:D12P_FL_EXPECT='0xb100'; .\d3d12probe.exe -fl`（离屏）。`uavonly_fsc_*` 与 `noout_samples_*` 与 WARP 逐像素相同、没有 `removed=0x887a0006`；详细开关轮里这些子测试的 `rendering pass opened` 行是 `color slots 0, depth stencil 0, area 16384x16384, layers 1`；内核日志没有 `chunk limit reached`、`unhandled page fault` 与 `CS_FATAL`。
