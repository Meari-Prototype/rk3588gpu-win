# 设备丢失的测试

## 单元测试

| 组名 | 覆盖内容 | 命令 |
|---|---|---|
| `d3d10umd_umd_policy` | 映射失败时的上报策略：本次刚判出丢失就不再上报；此前已丢时资源映射返回设备移除、void 入口不再上报 | 随 d3d10umd 单测运行 |
| `pan_resource_map_fail` | 资源映射失败时的原因行：每个原因都有写法，越界的原因不计数；同一原因仅第一次返回真，之后仅计数，各原因互不影响；行中有分配句柄、字节数、返回码与设备移除标志，来自内核调用的失败注明 NTSTATUS 在前一行；各字段取最长值时行长小于缓冲大小。输入用板上原值：分配句柄 `0xc0003a80`、分配 45056 字节、`STATUS_DEVICE_REMOVED` | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test` |
| `pan_wddm_kmod_paging` 第 15 组 | 设备移除后 CPU 等待不会一直阻塞：设备还在时有限等待按时返回超时、途中查询过设备；登记后栅栏到点而事件没置位，第一段到点就返回成功；无限等待途中查询设备得到移除，约一段内回 `-ENODEV` 并标记；已移除后再等不进内核；建分配回 `D3DDDIERR_DEVICEREMOVED` 即标记，随后的无限 BO 等待立即回假。输入用板上原值：栅栏 `0x4f7`/点 `0x4f8`、栅栏 `0x272a`/点 `0x272d`、分配 65536 字节 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test` |
| `pan_csf_lost_plan` | 组故障之后的判定次序（`pan_csf_lost_plan.h`）：组致命故障、VM 可用、设备已被系统置错 → 按设备置错上报、不重建（开发板实测：`clprobe -groupfault` 那次故障，`FATAL_FAULT` 加 0xC01E0200 后重建里的建组回 `0xC0000017`）；组故障、设备完好 → 重建；`TIMEDOUT`、设备完好 → 重建；VM 不可用、设备已移除 → 按移除上报；组状态 0 → 不重建。复位状态与来源短串逐行核对（置错带 `INNOCENT` 时按无罪，`INNOCENT` 只与超时同现） | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost` |
| `pan_wddm_devstate_log` | 置错误态时补读设备状态的日志拼行（`pan_wddm_devstate_log.h`）：`D3DKMT_DEVICEEXECUTION_STATE` 的每个取值各拼一遍，短名与取值对得上；板上实测的页错误读数（flags `0x1`、va `0x10005d000`，执行状态 7）拼出的行含全部字段；查询失败时 nt 照原值出现在行里；最长行不截断，小缓冲截断后仍是结尾 0 的字符串 | `pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Suites panfrost` |

- `d3d10umd_umd_policy` 的注册位置在 kmod 的 `meson.build`，与放行名单的单测同一处；`pan_wddm_kmod_paging` 也在那里，只在 x64 上运行。
- `pan_csf_lost_plan` 注册在 gallium 的 `panfrost/meson.build`，`pan_wddm_devstate_log` 注册在 kmod 的 `meson.build`，两者都只在 x64 上运行。
- 检查点、重建与上报本身要真屏与内核，没有 PC 单测。
- `panfrost_ptr_map` 的失败路径本身没有 PC 单测：PC 单测档不编译 gallium 的 panfrost，主机上也无法创建 panfrost 屏幕与上下文；现有的故障注入开关 `PAN_WDDM_TEST_FAIL_REINIT` 仅让上下文重建失败，不让分配失败。`pan_resource_map_fail` 测的是它调用的纯函数（`pan_resource_map_fail.h`），在 PC 单测档注册在 kmod 的 `meson.build`，启用 gallium panfrost 的档注册在 `gallium/drivers/panfrost/meson.build`。

## 开发板测试

工具：`mesa/tests/d3d11probe/d3d11probe.exe` 的 `-hang` 模式（画挂死的一批，再轮询设备移除原因）、故障注入开关 `PAN_WDDM_TEST_FAIL_REINIT=1`，与 OpenCL 一侧的 `mesa/tests/out/arm64/clprobe.exe -loader -groupfault`。

### 组故障之后按设备丢失上报，不重建

1. `HwSch` = 0，会话 1 运行 `clprobe -loader -groupfault`。判：
   - `TEST groupfault PASS`：故障内核与之后同队列排的两个正常内核的事件都在 10 秒内以负的错误码结束，进程不崩溃。
   - 用户态日志有 `the system put the kernel device in the error state: the context is not re-initialized`，且其后没有 `D3DKMTCreateContextVirtual(group) failed`。
   - `0xC01E0200` 那行之后带出 `D3DKMTGetDeviceState` 的读数，执行状态期望 7（`ERROR_DMAPAGEFAULT`）。
   - 内核日志没有 TDR 与整卡复位。
2. 同一次输出里记下 `INFO groupfault.newctx err=<码> result=<ok|wrong|n/a>`：设备丢失之后新建的 `cl_context` 能不能建、能不能算。这个读数决定设备丢失后的恢复做法走哪一支（候选见 [design.md](design.md) 的待定一节）。
3. `HwSch` = 1 再运行一次第 1 条并记下读数：硬件调度路径的组故障由 `HWQUEUE_PAGE_FAULTED` 上报，设备是否同样被置错还没有数据。

### 重启 GPU 设备后外壳重画

现象、判定条件与各字段的含义见 [troubleshooting.md](troubleshooting.md)。

1. 装要测的驱动包，用扩展模式，两个口都亮。
2. 把 `tools/board/shell-redraw-capture.ps1` 拷到开发板（板上副本按惯例放 `C:\rock5t\tmp\`），用管理员 pwsh 7 运行。控制台要有用户登录。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\shell-redraw-capture.ps1 -OutDir C:\rock5t\tmp\shellcap -Restarts 5
   ```

3. 每次重启后用 Linkr 截一张图。脚本每次重启后等 `-Interval` 秒（缺省 20），截图在这段时间之后做。
4. 判：
   - 有修复时：5 行 `RESULT restart` 都是 `shell=ok`；Linkr 每张都有壁纸、图标与任务栏。
   - 没有修复时：每个 `r<n>\` 都有 `procs-*.txt`、`win-*.txt`、`umd\`、`events.txt`、`kernel.txt`。判为 `gray` 或 `notaskbar` 的那几行另有 `hung=` 的取值（不是 `na`）与 `dump=<字节数>`（同一个资源管理器只在第一次存，之后是 `same`），`win-after.txt` 里有两行 `HUNG`，目录里有 `explorer-<pid>.dmp`。取回整个 `-OutDir` 目录分析，转储约几百 MB。
   - 采集期间：`klog_faults` 都是 0，`sys_4101_4102` 都是 0。
5. 电脑上只能自测打印的命令：

   ```
   pwsh -NoProfile -File tools\board\shell-redraw-capture.ps1 -OutDir tmp\x -WhatIf
   ```

   结果：每次重启打印 10 行 `STEP` 与一行 `RESULT restart <n> shell=whatif`，不建目录、不执行命令。两行会话 1 探测的 `STEP` 写明窗口判为 `gray|notaskbar` 时另调 `IsHungAppWindow` 与 `SendMessageTimeout`；最后一行 `STEP` 是存转储。

### 原地升级与重启设备时进程不停止响应

背景与转储结论见 [troubleshooting.md](troubleshooting.md) 的"原地升级与重启设备时长寿命进程停止响应"。两个驱动包 A、B 都包含该节所写的用户态驱动处理（设备移除后 CPU 等待不再无限阻塞）。

1. 在会话 1 运行长时窗口探针 `d3d11probe -longwin 300`（静止画面：深灰底、左上青绿三角，不闪烁），运行中把 A 原地升级成 B；再运行一次，把 B 降回 A。
2. 判：每次在装包那次停设备（内核日志的 `stop+release` 或 `stop device`）之后 10 秒内打出 `longwin removal 1`，进程不停止响应。重建成不成功不在这里判。日志里可能有 `pan_wddm_kmod: create_allocation2 returned STATUS_DEVICE_REMOVED` 与 `pan_wddm_fence: CPU wait stopped, device removed`。
3. 同一次开机里连做三次原地升级，中间夹一次 `pnputil /restart-device "ACPI\RKCP3005\0"`，不重启 dwm。判：每次之后 `gpudiag disp` 的 `present calls` 增长，Linkr 截图是桌面且随窗口变化而变。
4. 只重启设备时，探针仍正常收到移除，与开发板实测相同。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-13 | 未记录 | `-hang` 的 `hang_removed` 与 `hang_recover` 都 PASS；UMD 日志在 Flush 检查点上报一次设备移除 |
| 2026-10-13 | 注入档（`PAN_WDDM_TEST_FAIL_REINIT=1`） | 模拟组丢失并让重建失败后，下一次资源映射上报设备移除；探针余下项按预期失败，`pass=2 fail=6` |
| 2026-10-15 | 未记录 | 重启显示设备造成的真移除，在资源映射检查点上报一次 |
| 2026-10-29 | 0.0.1029.1642、0.0.1029.1713 | 重启 GPU 设备后外壳重画：没有修复。灰屏一轮 5 次都是 `shell=gray`，采集齐全；换一次开机后 14 次都是 `shell=ok`；采集期间没有页错误，没有 4101、4102 |
| 2026-10-30 | 0.0.1030.1858 | 外壳不重画又出现一次（删 `DeepColor` 后重启设备），没有运行采集脚本：证据是整段内核日志与资源管理器日志末尾 25 行。资源管理器重建了一个设备，0.12 秒后销毁，不再建 |
| 2026-10-31 | 0.0.1031.1456、.1827、.1901 | 没有修复：长时窗口探针在两次换映像时停止响应，dwm 的合成线程在一次重启设备时停止响应，都停在无限的 CPU 等待里（转储结论见 troubleshooting.md） |
| 2026-11-02 | 0.0.1102.1229 | 修复：设 `DeepColor` 重启 GPU 设备两次，删开关再重启一次。资源管理器没有退出，没有应用程序错误与错误报告事件；资源管理器的日志记一行映射失败的原因，不再断言退出。内核日志没有页错误与 GPU 故障 |

- 第一行的日志原文是 `d3d10umd: device lost at Flush (reset status 3), 设备丢失已上报 D3DDDIERR_DEVICEREMOVED`，复位状态 3 = 未知复位。
- 第三行的日志原文是 `d3d10umd: device lost at ResourceMap (reset status 1), …`，复位状态 1 = 本上下文有罪。
- 注入档的日志里先有 `csf_submit_batch: simulating group loss` 与 `panfrost_context_reinit: fail injected`，之后才是上报行。
- 驱动包一列写"未记录"的两行，是当时的包目录没有留存。
- 最后一行的映射失败原因行原文是 `MESA: error: panfrost: map failed: AFBC/AFRC staging resource creation (resource_create returned NULL), …`：设备已移除，建暂存资源失败，映射向调用方返回失败。
