# 11_1 上报的测试

本文写单元测试、电脑上的整链与开发板判据。设计见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 单元测试

测名 `d3d10umd_umd_policy`，源码 `src/gallium/frontends/d3d10umd/common/UmdPolicyCaps_test.cpp`。覆盖：

- 开关取值：不设、`1`、`0`、空串、`true`、` 1`、`1 `、`11`、`1x`；与回退开关打开、D3D11.1 接口开关关闭的组合。
- 类型 130 的值：最高档 0、1、2、3、4、7、8、9，`fl101` 为真与假两组。期望值依次是 `0x3`、`0x3`、`0x7`、`0xF`；12_x 与表外值是 `0xF`；`fl101` 为假时是 `0`。
- 等级取出：`D3D11DDI_3DPIPELINELEVEL` 的 0～8 与表外值，`Flags` 原样输入；电脑实测的 11_0 设备 `Flags=0x00000004` 与 11_1 设备 `Flags=0x00000006`。
- 类型 129 的计算位：开关打开时报 `0x2`，不设时全 0。

另有两个相关单测补了边界：

- `d3d10umd_fl_limit`（`FlLimitCheck_test.cpp`）：`NeedsFullCheck` 对 4～8（9_1～12_1）与表外的 9 返回假。
- `d3d10umd_uav_bind`（`UavBindPolicy_test.cpp`）：`ResolveSlotRange` 的个数取 7 与 63 时不钳位。

命令：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\c-x64
```

结果：`Ok 98 / Fail 0 / Skipped 1`。

## 电脑上的整链

用 `-swdll` 把被测设备建在软件驱动模块上，经过整条运行时与 DDI 链。探针进程设 `RK_D3D10_FAKE_SCREEN=pan10`，不设 `RK_UMD_FL11`（缺省报 11_1）。

| 命令 | 结果 |
|---|---|
| `fl11probe -warp -rep -fmt -f111 -fl 11_1` | `RESULT pass=20 fail=0 skip=0 exit=0 fl=11_1` |
| `fl11probe -warp -cs -uav -sm5 -pipe` | `RESULT pass=35 fail=0 skip=0 exit=0 fl=11_0` |
| `fl11probe -swdll <x64 DLL> -rep -fl 11_1` | `TEST device_created PASS dut=11_1 ref=11_1`；`RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1` |
| `fl11probe -swdll <x64 DLL> -cs -uav` | `RESULT pass=21 fail=0 skip=0 exit=0 fl=11_0` |

同一进程的用户态驱动日志：

```
GetCaps: fl11 switch: on -> report FL 11_0 and 11_1 in 3DPIPELINESUPPORT (env RK_UMD_FL11=1)
GetCaps: flcheck precheck: highest FL 10_1; the test switch reports 11_1 anyway
GetCaps: 3DPIPELINESUPPORT Caps=0xf
CreateDevice: D3D11.1 DDI device (FL 11_1)
CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source env RK_UMD_FL11=1 (test switch))
```

开关不设时没有 `fl11 switch` 行；档位行、等级行与自查行按原样写。软件屏（`-swdll` 自动设 `RK_D3D10_SW=1`）的预核只到 10_1，类型 130 的行是 `Caps=0x3`，等级行的来源是 `default`；硬件屏、没有关闭开关时是 `Caps=0xf`、等级 11_1。

## 开发板判据

探针进程在 ssh 会话里不设 `RK_UMD_FL11`（缺省报 11_1）与 `RK_UMD_ALLOW`（放行条目已被忽略），离屏运行。

- ARM64、x64、x86 版各运行一次 `fl11probe -rep -fmt -f111 -fl 11_1`，以 WARP 为参照逐项比对：`RESULT … fail=0 … fl=11_1`。SKIP 只允许 `uavs_hs_ds` 与两项 `fmt_16bpp_rt5551`、`fmt_16bpp_rt4444`，白名单只在参照侧缺支持位时用到：探针那时才记 SKIP。WARP 报这两个格式的全位，电脑上两项都 PASS，`skip=0`。
- 用户态驱动日志有 `Caps=0xf` 与等级行 `device pipeline level 11_1`（不设开关时没有 `fl11 switch` 行）。
- 开关不设时 `fl11probe` 缺省套的日志也有档位行、等级行与自查行，等级是 11_x；dwm 的等级行是 11_x、来源 `default`。
