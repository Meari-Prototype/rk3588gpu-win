# 屏幕旋转的测试

- 文档号：`DSP-TOP-ROT`。

本文件写旋转的单元测试、开发板测试与验证记录。

## 单元测试

两组都写在 `test/hosttest_disp.c`：

| 组 | 函数 | 条数 | 覆盖内容 |
|---|---|---|---|
| `DSP-TOP-ROT rotation` | `TestRotation` | 33 | 路径旋转值换角度、桌面尺寸换算、源宽高与目标有效区核对 |
| `DSP-TOP-ROT path fields` | `TestPathFields` | 23 | 路径字段的接受口径与拒因次序 |

`DSP-TOP-ROT` 覆盖：

| 内容 | 条数 | 例子 |
|---|---|---|
| 路径旋转值换角度 | 10 | 1 换 0°、2 换 90°、3 换 180°、4 换 270°；0、254、255 按 Identity；5 到 16 与 17、18、19 全拒，失败时角度清零 |
| 桌面尺寸换算 | 6 | 1920×1080 在 0/180 不变、90/270 变成 1080×1920；45° 返回 0 且出参不动；出参可空 |
| 源宽高与目标有效区核对 | 17 | 四种旋转都要求相等：1920×1080 的源在 0/90/180/270 都合格；1080×1920 的竖排源在四种角度都不合格；竖排目标 1080×1920 配 1080×1920 的源在 90° 合格；4K 一例；目标高为 0、源几何为 0、254、255、0 各一例；18 与 5 到 16 按角度问题拒 |

- 源宽高核对那一组用的是开发板上的真实输入：目标 1920×1080、路径旋转 2 与 4，以及改动之前驱动报告的 1080×1920 竖排源。
- 旋转值 5 到 16 的 12 个偏移组合各输入一次，都按角度问题拒（本驱动只报告 `Offset0`，系统不会 pin 它们）。

`DSP-TOP-ROT` 覆盖：

| 内容 | 条数 | 例子 |
|---|---|---|
| 未定的旋转与缩放 | 6 | 0、254、255 三个值在旋转与缩放上各输入一次，都接受；旋转返回 0 度 |
| 四种已定旋转 | 4 | 1 换 0°、2 换 90°、3 换 180°、4 换 270° |
| 带偏移的旋转与不认识的值 | 2 | 5 到 16 全拒且角度清零；旧代码误用的 17、18 也拒 |
| 缩放的明确不支持值 | 1 | 2、3、4、5、253 全拒 |
| Gamma 与颜色基准 | 5 | Gamma 0、1、2、3 接受、4 起拒；颜色基准 0/3 接受；1、2、4、5 拒 |
| 拒因次序 | 1 | 多个字段都不合格时报告 Gamma，角度清零 |
| 旋转是否已 pin | 2 | 1 到 4 报告已 pin；0、254、255 与 5 报告未 pin |

开发板上拒绝过的那一组（Gamma 1、缩放 255、旋转 255、颜色基准 0）在 `DSP-TOP-ROT` 的第一条里原样输入过一次，判接受。

命令（电脑上）：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`compile: ok (0 warnings)`、`RESULT: PASS`、末行 `SELFTEST-DISP: PASS`。关键行是 `hosttest_disp: <n> ok, 0 FAIL`。

有三处改动不在纯函数里，单测覆盖不到：

| 改动 | 位置 | 怎么验 |
|---|---|---|
| `DescribeAllocation` 报告主表面的旋转（返回 -1） | `driver/alloc.c` 的 `RkgDxgkDescribeAllocation`、`driver/dispout_vidpn.c` 的 `RkgDispDescribeRotation` | 要 `Disp` 上下文，进不了主机单测；板上看 `alloc: describe … rotation -1` 与 `-Rotate` 的结果 |
| 源模式的宽高不再对换 | `driver/dispout_vidpn.c` 的 `RkgDispAddSourceModes` | 板上看 `enum: … src … first 1920x1080` 与 `commit: … rot 2` |
| `-Rotate` 对换宽高与 `request:` 一行 | `tools/board/display-mode.ps1` 的 `Get-RotateRequest`、`Invoke-Work` | 解析器检查语法；板上看 `request: rotation 90 deg (dmDisplayOrientation 1) 1080x1920` 与 `changed=yes` |

`RKG_DISP_ROT_*` 与 `RKG_DISP_PATH_FIELD_*` 的编码在纯头 `driver/dispout_calc.h`，驱动、纯函数文件与主机单测共用。

## 开发板测试

工具：`tools/board/display-mode.ps1 -Rotate <0|90|180|270>`，在会话 1 里调 `ChangeDisplaySettingsEx`；用法见该脚本与 `docs/testing/helpers/board-scripts/`。

步骤：

1. 装包，`tools/board/reboot-wait.sh` 重启开发板（新路径是缺省）。结果：采集卡是正常横屏桌面。
2. 在会话 1 运行 `display-mode.ps1 -Rotate 90`。结果：不蓝屏，采集卡是竖屏桌面，日志有 `disp.vidpn: commit: source 0 … rot 2`；脚本的 `request:` 一行写的是 `1080x1920`（横转竖要对换宽高）。
3. 运行 `display-mode.ps1 -Rotate 0`。结果：回到横屏，日志的 `rot` 回到 1。
4. 运行 `display-mode.ps1 -Query`。结果：报告的尺寸与方向与采集卡截图一致。

> 注意：新路径下画面黑超过 30 s 时，`GpuDisplay` 写 0 只关显示功能供排查，不切回旧显示路径。

日志里要核的原文：

- `I disp.vidpn: enum:` 之后的 `pfnUpdatePathSupportInfo` 不再报告错误（`update scaling/rotation support failed` 一行不出现）。
- `I disp.vidpn: is supported: path 0->0 rot 2 (90 deg) src 1920x1080 tgt 1920x1080`：源模式与目标同尺寸。出现 `1080x1920` 的源模式说明又在对换。
- `I disp.vidpn: enum: path 0->0 rot 2 (90 deg): src … first 1920x1080, tgt … 1920x1080, desktop 1080x1920`：桌面尺寸与主表面尺寸分开写。
- `I disp.vidpn: commit: source 0 <W>x<H> stride <n> fmt 21 rot <2|4> -> visible 1`，`rot 2` 是 90°、`rot 4` 是 270°。
- `I alloc: describe #N <句柄> (standard main) flags 0x0: 1920x1080 fmt 21 refresh 60/1 rotation -1`：主表面每一条都记，旋转是 -1。
- `W disp.vidpn: commit: source 0 … does not match target … after <n> degree rotation, rejected` 不出现。
- `W ddi: Present #N rotate flags 0x80 …` 不出现；停设备的 `disp present counts` 里 `rotate 0`。
- `W disp.vidpn: is supported: path … field … rejected` 不出现；`is supported` 的结束行带 `supported 1`、不带 `rejects:`。

切片 `DSP-TOP-ROT:rotate-describe`（[board-checks.psd1](board-checks.psd1)，约 3 分钟）自动做第 2～4 步：在控制台会话里先用 `display-topo.ps1 -Mode save` 存下拓扑，`display-mode.ps1 -Rotate 90` → `-Query` → `-Rotate 0`，片末 `display-topo.ps1 -Mode restore` 恢复。判据：两次 `RESULT` 行 `failed=no`；转 90° 的内核日志有 `disp.vidpn: commit: source <n> … rot 2`，转回之后 `rot 1`（源号随主显示器，不写死）；转 90° 之后主表面的描述行（`alloc: describe #… (standard main)` 或 `(shared surface main)`）旋转 -1、刷新率不是 `0/0`，两步都没有旋转不是 -1 或刷新率为 0 的主表面描述行；`does not match target … rejected` 与 `update scaling/rotation support failed` 不出现；两步内核日志没有 `E` 行。描述行经 `driver/alloc.c` 的 `RkgDxgkDescribeAllocation`：旋转经 `RKG_CORE_HOOKS.DispRotation`，共享表面的刷新率经 `DispRefreshRate`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.1310 | 不通过。新路径开机后 `is supported` 13 次全是 `supported 0`，没有模式切换，桌面落到 Microsoft Basic Display Driver；`-Rotate 90` 返回 `DISP_CHANGE_BADMODE` |
| 2026-10-22 | 0.0.1022.1404 | 部分通过。新路径开机 `is supported` 全是 `supported 1`，模式切换确认，60 Hz 桌面。`-Rotate 90` 返回 `DISP_CHANGE_BADMODE`，驱动没收到提交：脚本转 90° 时没对换宽高。`-Rotate 180` 提交带 `rot 3`，随后显示源被反复设成不可见、主表面被丢弃，采集卡全黑；`-Rotate 0` 恢复 |
| 2026-10-22 | 0.0.1022.1515 | 部分通过。`-Rotate 180` 成功，采集卡是倒置的完整桌面，`alloc: describe … rotation 3`；转的时候第一块新主表面仍被丢弃一次。`-Rotate 90`、`-Rotate 270` 返回 `DISP_CHANGE_SUCCESSFUL`，但系统没提交竖屏配置，直接 `commit: 0 path(s)`，GPU 显示器从桌面消失 |
| 2026-10-22 | 0.0.1022.1813 | 通过。新路径上依次 `-Rotate 90`、`0`、`270`、`0`、`180`、`0`，每次都返回 `changed=yes`，GPU 显示器一直在桌面上。90° 与 270° 是方向相反的竖屏桌面（`1080x1920`，`orient=1` 与 `3`），180° 是倒置的完整桌面，转回 0° 都恢复。`is supported` 全是 `supported 1`；主表面的 `describe` 全是 `rotation -1`；整次开机没有 `0 path(s)`、`does not match target`、`rotate flags` |
