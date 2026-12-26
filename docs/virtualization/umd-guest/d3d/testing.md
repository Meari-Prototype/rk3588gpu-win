# D3D 用户态驱动的测试

本文件写本模块的主机单元测试、上板步骤、判据与验证记录。日志行原文与开关的取值见 [reference.md](reference.md)，取法与环境见 [design.md](design.md)。

## 单元测试

组名 `d3d10umd_umd_policy`，覆盖两处判定。一是适配器的识别与选法。输入用板上原值：来宾三条是显示侧 `0x10a`、渲染侧 `0x181`、不是本驱动的 `0x105`，宿主两条是 `0x10b` 本驱动与 `0x105` 不是。另外覆盖只有一个适配器、只有显示侧、私有查询失败、类型查询失败、间接显示设备、一个都不是本驱动，以及 `Paravirtualized` 位 0 与 1。二是注册表回执。覆盖读到的三种结果、值不存在、长度不对、类型不对、回调失败、回调缺失、请求换了键或查询类型、表格外的状态。`0x88760873`（`D3DDDIERR_INVALIDHANDLE`）按打开中与打开后两种时机各输入一遍（`src/gallium/frontends/d3d10umd/common/UmdPolicy_test.cpp` 中"半虚拟化适配器的识别"与"开关的第四处来源：宿主驱动的注册表"两节）。

1. 在仓库根目录编译并运行 x64 单元测试。

   ```
   pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码根> -BuildDir <构建目录>
   ```

   结果：`Fail: 0`，`Ok` 不少于改动前。明细在 `<构建目录>\meson-logs\testlog.txt`（`mesa\build.ps1`）。

> 注意：不给这两个参数时，脚本编 `mesa\src\mesa-26.0.8`。在别的源码树里改过 `d3d10umd` 时，`-Src` 要给那份源码树，否则测的是旧代码。

## 上板步骤

生成驱动包、装包、开来宾与收尾的共用步骤见[中模块的汇总页](../testing.md)。本模块的步骤从装包之后开始。

1. 装包并重启后，运行宿主回归。

   ```
   pwsh -NoProfile -File tools\run-stage2-t4b.ps1 -Session1 -GlExpect pass
   ```

   结果：末行 `RESULT: PASS`，0 失败。
2. 看宿主的 `C:\rock5t\tmp\d3d10umd-*.log`。

   结果：适配器识别那一行是 `pv adapter: 0`，`Value=` 后面是系统给的原值。它前面有 `pv adapter scan: <个数> adapter(s)` 与一行 `verdict=ours ('QKGR' reply)`。最后一行的 `selected adapter <下标>` 指向那一行。
3. 来宾运行 ARM64 的 `d3d11probe`。

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\run-in-guest.ps1 -Name d3d11-arm64 -Probe <mesa>\tests\out\arm64\d3d11probe.exe
   ```

   结果：取回的 `stdout.txt` 末行是 `RESULT pass=8 fail=0 exit=0 fl=<等级>`，`fl=` 与宿主相同；取回的日志里有 `pv adapter: 1`。它前面有 `pv adapter scan: <个数> adapter(s)`。本 GPU 的显示侧一行是 `type=0x0000010a render=0 display=1 verdict=not ours (display side of our driver: ...)`；渲染侧一行是 `type=0x00000181 render=1 display=0 verdict=ours ('QKGR' reply)`；别的驱动一行是 `type=0x00000105 render=1 display=0 verdict=not ours (reply magic 0x00000002, not 'QKGR')` 或不回 `'QKGR'` 的同类写法。最后一行的 `selected adapter <下标>` 指向 `verdict=ours` 那一行。
4. 来宾运行 x64 的 `d3d11probe`。

   第 3 步的命令，`-Name` 换成 `d3d11-x64`，`-Probe` 换成 `x64` 目录的那份。结果与第 3 步相同。
5. 在宿主的适配器键上设"功能级别退回 10.0"。

   ```
   reg add "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<实例号>" /v RK_UMD_FL100 /t REG_DWORD /d 1 /f
   ```
6. 来宾再运行一次 ARM64 的 `d3d11probe`。

   结果：`fl=` 变成 `10_0`，日志里有 `reg switch RK_UMD_FL100=1 (adapter key, REG_DWORD)`。
7. 删掉这个值。

   ```
   reg delete "HKLM\SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}\<实例号>" /v RK_UMD_FL100 /f
   ```
8. 来宾再运行一次 ARM64 的 `d3d11probe`。

   结果：`fl=` 回到宿主的缺省功能等级。日志里先有一行 `reg switch RK_UMD_FL100: not read (pfnQueryAdapterInfoCb2 returned 0x88760873, D3DDDIERR_INVALIDHANDLE: the D3D11 runtime's code for STATUS_OBJECT_NAME_NOT_FOUND 0xC0000034, ...); the three file sources decide, read again after OpenAdapter returns`，随后有一行 `reg switch RK_UMD_FL100: not set (pfnQueryAdapterInfoCb2 returned 0x88760873, D3DDDIERR_INVALIDHANDLE, again after OpenAdapter returned: ...)`。

> 注意：第 5 到 8 步之间不重启 GPU 设备。宿主上已打开适配器的进程不受影响，重开进程才读新值。

## 判据

| 项 | 通过 | 不通过 |
|---|---|---|
| 宿主的适配器识别 | 日志里 `pv adapter: 0`；`pv adapter scan:` 里有一行 `verdict=ours ('QKGR' reply)`，`selected adapter <下标>` 指向它 | `pv adapter: 1`：宿主被识别为来宾；或没有 `verdict=ours` 的行 |
| 来宾的适配器识别 | 取回的日志里 `pv adapter: 1`；`pv adapter scan:` 里显示侧 `0x10a` 是 `verdict=not ours (display side ...)`，渲染侧 `0x181` 是 `verdict=ours ('QKGR' reply)`，`selected adapter <下标>` 指向渲染侧那一行 | `pv adapter: 0` 且带取不到的原因：按原因分入口与返回值；或 `selected adapter` 指向显示侧那一行（`render=0`） |
| 来宾的功能级别 | `fl=` 与宿主相同 | `fl=` 与宿主不同且没有设开关 |
| 注册表这一路 | 设 1 后 `fl=10_0`，日志有 `reg switch RK_UMD_FL100=1 (adapter key, REG_DWORD)`；删掉后回到宿主的缺省功能等级，日志有 `not set` | 设了不生效：看 `reg switch` 那一行的原因；删掉后仍是 `not read`（没写 `not set`）：看 `GetSupportedVersions` 的重读有没有执行 |

## 验证记录

| 日期 | 驱动包 | 结论 | 证据目录 |
|---|---|---|---|
| 2026-10-31 | 0.0.1031.1214 | 来宾 `d3d11probe` ARM64 与 x64 都 `RESULT pass=8 fail=0 exit=0 fl=10_1`，但识别行是 `pv adapter: 0`：选中显示侧 `0x10a`（`selected adapter 0 of 3`），渲染侧 `0x181` 也回了 `'QKGR'`。这一包的识别规则不对，不判通过 | — |
| 2026-10-31 | 0.0.1031.2247 | 通过：来宾 `d3d11probe` ARM64 与 x64 都是 `RESULT pass=8 fail=0 exit=0 fl=10_1`；识别行 `[0] … type=0x0000010a render=0 display=1 verdict=not ours (display side of our driver …)`、`[1] … type=0x00000181 render=1 display=0 verdict=ours`、`pv adapter: 1 (selected adapter 1 of 3, … render=1 display=0, Paravirtualized bit set …)`；宿主设 `RK_UMD_FL100` = 1 时，来宾 `fl=10_0`；删除后 `fl=10_1`。宿主核对 `RESULT pass=8 fail=0 exit=0 fl=10_1`，`pv adapter: 0` | — |
