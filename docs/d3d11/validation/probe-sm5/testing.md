# 着色器模型 5.0 的探针的测试

本文件写 `-sm5` 的自测命令、判据与验证记录。

## 编译

```
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch arm64
pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x86
```

结果：三次退出码 0，`fl11probe.exe` 0 警告，末行 `BUILD-TESTS PASS arch=<架构> programs=<n> warnings=0 machine=<X64/ARM64/X86>`。产物在 `mesa\tests\out\<架构>\fl11probe.exe`。

## 电脑上的比对

```
mesa\tests\out\x64\fl11probe.exe -warp -sm5
mesa\tests\out\x86\fl11probe.exe -warp -sm5
mesa\tests\out\x64\fl11probe.exe -warp -cs -uav -sm5
```

判据：`TEST sm5_*` 行没有 FAIL；末行 `RESULT … fail=0`。`sm5_iface` 在被测设备上没绑上着色器（两幅目标停在清屏色）时记 SKIP 并写细节；WARP 与硬件驱动上不会这样。

本项目的设备（电脑上的整链）：

```
$env:RK_UMD_FL11='1'
mesa\tests\out\x64\fl11probe.exe -swdll <x64 用户态驱动 DLL> -sm5
```

判据：`sm5_gather` 以外的五项 PASS 或按规则记 SKIP（`sm5_eval` 在软件屏上记 SKIP）。`sm5_gather` 在软件屏上报 FAIL 是软件屏的限制：`tgsi_exec` 不认比较形式 gather 的载体，寄存器偏移也只取 2x2 像素组第 0 个像素的值，见[README](README.md)的设备现状一节。

## 开发板

给探针进程设 `RK_UMD_FL11=1`（放行按缺省策略，未列在 `rk_umd_deny.txt` 的进程都放行），运行 `fl11probe -sm5`，判 `RESULT` 行 `fail=0` 且 `fl=11_0`；同时 `-cs`、`-uav` 的结果不变。

## 验证记录

| 日期 | 环境 | 结论 |
|---|---|---|
| 2026-11-01 | 电脑，`build-tests.ps1` 三架构 | x64、arm64、x86 三次退出码 0，0 警告 |
| 2026-11-01 | 电脑，`-warp -sm5`（x64 与 x86） | `pass=8 fail=0 skip=0`，六项全 PASS；`fl=11_0` |
| 2026-11-01 | 电脑，`-luid 0:0x140fe -sm5`（NVIDIA GeForce RTX 4070 SUPER）与 `-luid 0:0x1532b -sm5`（Intel(R) UHD Graphics 770） | 两次都是 `pass=8 fail=0 skip=0`；`sm5_eval` 的部分覆盖像素都是 0 |
| 2026-11-01 | 电脑，`-warp`（缺省三项 smoke）、`-warp -cs -uav` 与 `-warp -cs -uav -sm5` | `pass=5 fail=0`、`pass=21 fail=0` 与 `pass=27 fail=0 skip=0`，旧组不受影响 |
| 2026-11-01 | 电脑，`-swdll` 整链（x64 用户态驱动，`RK_UMD_FL11=1`） | `device_created PASS`；`sm5_deriv PASS`；`sm5_bits`、`sm5_gather` FAIL（翻译与 WARP 不同）；`sm5_eval` SKIP（多重采样目标 `hr=0x80070057`）；`sm5_iface` SKIP（`CreatePixelShader` 回 `0x8007000e`，当时没有接口的翻译）；运行 `sm5_call` 时软件屏的 TGSI 解释器断言，进程被结束，没有 `RESULT` 行 |
| 2026-11-02 | 电脑，`-swdll` 整链（x64 用户态驱动，`RK_UMD_FL11=1`，加入接口绑定之后） | `sm5_iface PASS`（`CRed`、`CGreen` 两张 64x64 与 WARP 逐位相同）；`sm5_bits`、`sm5_gather` 仍 FAIL，`sm5_eval` SKIP；运行 `sm5_call` 时软件屏的 TGSI 解释器仍在 `tgsi_exec.c` 的 `CondStackTop` 断言，没有 `RESULT` 行（既有问题）。`-cs` `pass=11 fail=0`、`-uav` `pass=12 fail=0` |
| 2026-11-02 | 开发板，0.0.1102.806（ARM64，`RK_UMD_FL11=1`、`RK_UMD_ALLOW=fl11probe.exe`） | `pass=5 fail=3 skip=0 fl=11_0`。`sm5_bits` FAIL：第 17 个字本项目 `0x7f`、WARP `0x32`，`msad` 按 HLSL 的 8 字节语义翻译，第 1～3 分量错；`sm5_gather` FAIL：像素 (15,29) 排序后第 3 个元素本项目 0、WARP 1；`sm5_call` FAIL：像素 (0,0) 第 0 通道本项目 0、WARP 1；后两项都是片元位置少 0.5（panfrost 只给整数像素坐标，`tgsi_to_nir` 没有补差值）。`sm5_deriv`、`sm5_eval`（部分覆盖像素 0 个）、`sm5_iface` PASS。同包 `-cs` 11/11、`-uav` 12/12 |
| 2026-11-02 | 电脑，`-swdll` 整链（x64 用户态驱动，`RK_UMD_FL11=1`，`msad` 逐分量翻译、片元位置补 0.5、SM4 条件块带标号之后） | `pass=6 fail=1 skip=1 fl=11_0`。`sm5_bits`、`sm5_deriv`、`sm5_iface`、`sm5_call` PASS（`sm5_call` 不再让 `tgsi_exec` 断言）；`sm5_eval` SKIP（多重采样目标 `hr=0x80070057`）；`sm5_gather` FAIL：像素 (0,0) 排序后第 3 个元素本项目 1、WARP 0，属软件屏的限制（见判据一段）。`-cs` `pass=11 fail=0`、`-uav` `pass=12 fail=0` |
| 2026-11-02 | 电脑，`-warp -sm5`（同上之后） | `pass=8 fail=0 skip=0 exit=0 fl=11_0`，六项全 PASS |
