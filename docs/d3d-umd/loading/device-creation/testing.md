# 设备创建的测试

上级：[设备创建与功能等级](README.md)。

## 单元测试

本模块没有专属单测。判定逻辑在 `UmdPolicy.h`，其中 `SwitchAttrsEnabled`（开关文件的属性判据，在 `UmdPolicy_test.cpp`）与 `PipelineSupportCaps`（在 `UmdPolicyCaps_test.cpp`）由 `d3d10umd_umd_policy` 覆盖，测名 `d3d10umd_umd_policy`。

```
meson test -C <构建目录> d3d10umd_umd_policy
```

预期输出：`Ok: 1`。

- `PipelineSupportCaps` 的取值与功能等级测试开关、等级取出已由单测覆盖：开关取值不设、`1`、`0`、空串、` 1`、`00`、`true`、`110`；与回退开关、D3D11.1 接口开关的组合；`3DPIPELINESUPPORT` 的值；129 着色器能力的计算位；`D3D11DDI_3DPIPELINELEVEL` 每个值（0～8）经取出函数后的存值与日志名。
- 两个关闭开关的判定 `FlLevelCapFor` 与最高档 `HighestReportedFor`、`ModeFor` 由 `FlLimitCheck_test.cpp` 覆盖（测名 `d3d10umd_fl_limit`）：env/固定文件/DLL 文件的组合、两个开关同时在场的次序、环境变量其它取值按不设。
- 覆盖不到的部分：回退开关、两个关闭开关与 FL11 测试开关的系统侧读取在 `X3Smoke.cpp` 里带系统调用，留给电脑整链与开发板验证。
- 建设备的失败出口（CSO 上下文与两个空着色器建不出时的逆序拆解、回 `E_OUTOFMEMORY`）也不在任何单测程序里：`Device.cpp` 要 WDK 的建屏与运行时回调，单测程序编不进来。这一条按代码核对（拆解的对象集合与 `DestroyDevice` 相同，次序按建立的逆序：两个空着色器 → CSO 上下文 → pipe → 屏 → 设备锁；失败判断在绑定空着色器之前）与三档编译验收，判定见[设备创建与功能等级 › 建设备时向 panfrost 要什么](README.md#建设备时向-panfrost-要什么)。

## 电脑上的四轮

`fl11probe -swdll <x64 DLL> -rep -fl 11_1`，软件屏（`-swdll` 自动设 `RK_D3D10_SW=1`）。软件屏的预核只到 10_1：前三轮都报 `0x3`，请求 11_1 的探针在建设备时回 `0x887a0004`。这四轮用来核开关被读到、来源写对，不能核 11_0 与 11_1 的档位（要 panfrost 屏）。

| 轮 | 开关 | 探针结果 | 档位行 |
|---|---|---|---|
| 缺省档 | 无 | `TEST device_created FAIL dut hr=0x887a0004`，`exit=1 fl=none` | `GetCaps: fl level: highest 10_1 (1) (source default, precheck 10_1, test switch off)` |
| 退 10_1 | `RK_UMD_FL11=0` | 同上 | `GetCaps: fl level: highest 10_1 (1) (source env RK_UMD_FL11=0, precheck 10_1, test switch off)` |
| 退 11_0 | `RK_UMD_FL111=0` | 同上 | `GetCaps: fl level: highest 10_1 (1) (source env RK_UMD_FL111=0, precheck 10_1, test switch off)` |
| 测试开关 | `RK_UMD_FL11=1` | `TEST device_created PASS`、`RESULT pass=4 fail=0 skip=0 exit=0 fl=11_1` | `GetCaps: fl level: highest 11_1 (3) (source env RK_UMD_FL11=1 (test switch), precheck 10_1, test switch on)` |

测试开关一轮的等级行与自查行原文（软件屏，两档都停在 `tex2d`）：

```text
CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source env RK_UMD_FL11=1 (test switch))
flcheck: snapshot 2d=16384 cube_levels=13 3d_levels=12 layers=256 rt=8 aniso=16 so=4 cs_threads=1024 cs_local=32768 cs_grid=65535/65535/65535 input=32 stage_ins=2147483647/0/0/2147483647/2147483647/2147483647 images=64/0/0/64/64/64 buffers=32/0/0/32/32/32 formats=0xf80f force_samples=0
flcheck: level 11_0 fail item=tex2d subject=max_texture_cube_levels stage=- required=16384 actual=4096
flcheck: level 11_1 fail item=tex2d subject=max_texture_cube_levels stage=- required=16384 actual=4096
```

## 电脑上复现"缺省模式下整套核对不过"

未复现。条件：缺省模式要求预核到 11_x，即没有回退开关、D3D11.1 接口开着、不用软件屏、几何着色器开着；这台电脑没有 panfrost 屏，去掉 `RK_D3D10_SW` 时 panfrost 建屏失败，`CreateDevice` 在建屏这一步就回 `E_FAIL`，走不到整套核对。软件屏的预核只到 10_1，自查模式是 OFF，也不核对。测试开关一轮能走到整套核对失败（上面的自查行），但测试模式不拒。开发板判据第 2 条要记的 `D3D11CreateDevice` 返回与同进程再建一次的结果，在开发板上取。

## 开机黑屏的恢复

开机黑屏或 dwm 无法启动时按下列次序恢复，前一步恢复了就不做后一步；记录后提交问题并附日志原文。

1. ssh 能连上：建 `C:\rock5t\rk_umd_fl11_off.txt`，再 `Stop-Process -Name dwm -Force`（系统起新的 dwm）或重启；新 dwm 的等级行是 10_1、来源是这个文件即恢复。新开关本身不生效时，改建已上板验过的 D3D11.1 接口关闭文件 `C:\rock5t\rk_umd_d3d11_off.txt`（接口回到 D3D10.x，等级 10_1；见 [D3D11.1 接口 › 回退到 10.1 接口](../d3d11-1/reference.md)）。
2. ssh 连不上：开发板进 Armbian（`reboot-wait.sh` 报 `ARMBIAN UP` 时已在 Armbian；停止响应时手动断电重上电，缺省启动项是 Armbian），`ssh <开发板>` 后先运行 `sh /workspace/rock5t/gpu/tools/recover.sh status` 看 `/workspace`（即 Windows 的 `C:`）是否读写挂载，再建 `/workspace/rock5t/rk_umd_fl11_off.txt`，重启进入 Windows 后 `reboot-wait.sh wait 600`。
3. 关闭开关不能恢复（原因不在功能等级）：经 ssh 装回上一包，重启。
4. 仍不能恢复：在 Armbian 里用 `recover.sh` 查状态、取回日志并按需禁用 GPU 内核驱动（见[恢复脚本](../../../install/setup/recovery/README.md)），再查原因。旧显示路径已退役，没有回退包可用。

`/workspace` 只读（卷带未正常关机标记）时用 `mount -t ntfs3 -o rw,force <Windows 分区> /workspace` 强制读写挂载（做法同 `recover.sh`，见[恢复脚本](../../../install/setup/recovery/README.md)）。`recover.sh` 本身没有建开关文件的命令。

## 开发板判据第二段

1. 安装后重启：Linkr 截图是桌面；dwm 的用户态驱动日志里等级行是 11_x、来源 `default`，`flcheck: level 11_0 pass` 与 `level 11_1 pass` 两行都在。有一档不是 `pass` 时不合并，按上面的次序恢复后提交问题并附日志原文。
2. 不设 `RK_UMD_FL11`（只设放行用的 `RK_UMD_ALLOW=fl11probe.exe`）：三个架构的 `fl11probe -rep -fmt -f111 -fl 11_1` 为 `fail=0 skip=0 … fl=11_1`；`fl11probe -cs -uav -sm5 -pipe -tess` 为 `fail=0 skip=0 … fl=11_0`。
3. 关闭开关：建 `C:\rock5t\rk_umd_fl11_off.txt` 后重启，dwm 的等级行是 10_1、来源是这个文件；删掉、建 `C:\rock5t\rk_umd_fl111_off.txt` 后重启，等级行是 11_0；删掉后重启回到 11_1、来源 `default`。
4. 整套核对不过的拒绝分支在板上才走得到；日志写拒绝行与 `E_FAIL`，同一进程再建一次的结果一并记下。电脑上未复现，见上一节。

## 开发板测试

工具是 `d3d11probe`，参数见[图形测试程序](../../../testing/board/graphics-probes/README.md)。

| 探针组或参数 | 覆盖什么 | 判据 |
|---|---|---|
| 缺省套的 `device_created` | 逐个功能等级试建设备，任一建成即过 | `TEST device_created PASS` |
| `-fl101` 的 `fl101_dev_101` | 只请求 FL 10_1，必须建成并取得 10_1 | `FL101 req={10_1} hr=0x00000000 fl=10_1` |
| `-fl101` 的 `fl101_dev_list` | 请求 {11_0, 10_1, 10_0}，建成的等级要 ≥ 10_1 | `FL101 req={11_0,10_1,10_0} hr=0x00000000 fl=10_1` |
| `-fl10` | 主设备只试 FL 10_0 | `RESULT … fl=10_0` |
| `-swdll <驱动 DLL>` | 不经安装的驱动，直接装载指定的 DLL；用来对照软件屏与硬件屏 | `adapter="swdll:<路径>"` |

- 10.1 建成的判据是日志里的 `fl101: runtime accepted the FL 10_1 device` 一行。`CreateDevice: D3D10.1 DDI device (FL 10_1)` 在被拒时也输出，不能当判据。
- 回退开关的判据：开关文件生效后日志输出 `fl101 switch: OFF … (file C:\rock5t\rk_umd_fl100.txt) [changed]`，`GetCaps` 返回 0，`GetSupportedVersions` 只报 3 项，`CreateDevice` 收 `0x000a0009`（D3D10.0_7）。
- 电脑上的同一判据：开关打开时 `fl=10_0`，只请求 10_1 返回 `0x887a0004`。
- 电脑上复现开发板上的格式问答：设 `RK_D3D10_FAKE_SCREEN=pan10`，格式问题按 Mali-G610 的格式表回答，资源仍交软件屏（`Device.cpp` 的 `CheckFormatSupport`）。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-16 | 0.0.1016.1717 | 只请求 10_1 与 10_0 都返回 `0x887a0020`；dwm 进崩溃循环 |
| 2026-10-16 | 0.0.1016.1717 加开关文件 | 回退开关当场生效：只报 3 项、`GetCaps` 返回 0、设备建在 FL 10_0 上 |
| 2026-10-16 | 0.0.1016.2204 | 缺省 `fl=10_1`、`pass=8 fail=0`；`-fl101` 的建设备两项通过；dwm 以 10.1 建设备并被接受 |
| 2026-10-23 | 0.0.1023.206 | 缺省 `fl=10_1`、`pass=8 fail=0` |
| 2026-10-16 | 电脑，`-swdll` | 回退开关打开时 `fl=10_0`；只请求 10_1 返回 `0x887a0004` |
| 2026-10-31 | 电脑，x64 DLL，`fl11probe -swdll` | 不设 `RK_UMD_FL11`：请求 11_0 返回 `0x887a0004`，caps `0x3`；设 `RK_UMD_FL11=1`：caps `0x7`、129 报计算位、`TEST device_created PASS dut=11_0`、`fl=11_0`（第一段的值；第二段起测试开关报 `0xf`、`fl=11_1`） |
| 2026-11-07 | 电脑，x64 DLL，`fl11probe -swdll` | 缺省、`RK_UMD_FL11=0`、`RK_UMD_FL111=0` 三轮都 `Caps=0x3`、请求 11_1 回 `0x887a0004`；测试开关一轮 `Caps=0xf`、`pass=4 fail=0`、`fl=11_1`。原文见上“电脑上的四轮” |
| 2026-11-08 | 30.0.1108.135 | 通过（第二段判据）：两次开机 Linkr 截图都是桌面，dwm 的等级行 `CreateDevice: device pipeline level 11_1 (3, Flags=0x00000006, source default)` 与 `CreateDevice: device pipeline level 11_1 (3, Flags=0x00000017, source default)`，`GetCaps: fl level: highest 11_1 (3) (source default, precheck 11_1, test switch off)`，`flcheck: level 11_0 pass`、`flcheck: level 11_1 pass`；只设 `RK_UMD_ALLOW=fl11probe.exe` 时 `fl11probe -rep -fmt -f111 -fl 11_1` 在 ARM64、x64、x86 都是 `RESULT pass=20 fail=0 skip=0 exit=0 fl=11_1`，单独请求各档都建成对应等级，请求 `{11_1, 11_0, 10_1, 10_0}` 得 11_1，`CreateDevice` 等级行 9 行都是 `source default`；建 `C:\rock5t\rk_umd_fl11_off.txt` 后重启，桌面正常，`CreateDevice: device pipeline level 10_1 (1, Flags=0x00000002, source file C:\rock5t\rk_umd_fl11_off.txt)`，`d3d11probe` `fl=10_1`、`pass=8 fail=0`；删除它、建 `rk_umd_fl111_off.txt` 后重启，`device pipeline level 11_0 (2, Flags=0x00000004, source file C:\rock5t\rk_umd_fl111_off.txt)`，`d3d11probe` `fl=11_0`；两个都删除后重启，`device pipeline level 11_1 (3, Flags=0x00000006, source default)`，`d3d11probe` `fl=11_1`；三次都没有 `REJECT` 行 |
