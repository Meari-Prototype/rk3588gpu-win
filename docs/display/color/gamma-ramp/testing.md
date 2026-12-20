# Gamma 斜坡接口的测试

本文件写主机单测、用户态单测与验证记录。

## 主机单测

纯函数在 `driver/dispout_calc.c`，测试在 `test/hosttest_disp.c`，由 `test/run-disp.ps1` 编译并运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

- `DSP-CLR-RAMP` 覆盖类型 0～5 与一个越界值各一遍；`RGB256x3x16` 的恒等斜坡（输入第 j 项为 j × 257，j 取 0～255）与 `DXGI_1` 的恒等曲线（第 k 点为 k/1024、Scale 1、Offset 0）都换成恒等表；另有蓝通道 0.85 的斜坡、有符号的 Scale 与 Offset（红 Scale 2.0、绿 Offset −0.25、蓝 Scale 2.0 加 Offset −0.5、蓝 Offset −1 全为 0，乘加之后才夹到 [0, 1]）、Scale 1e6 不溢出、`DataSize` 不符、空指针，以及 `float` 的 NaN、正负无穷、负数、非规格化数位型。运行时用 SDK 的 `D3DDDI_GAMMA_RAMP_DXGI_1` 原样造输入。
- `DSP-CLR-RAMP` 核对按目标的处置：每种斜坡类型一遍、目标号越界、复制模式下两个目标先后设不同斜坡（目标 0 装 VP2、目标 1 只存不装）、目标未连接、口在待机、端口不可用，以及处置与原因的名字函数。

结果：`DSP-CLR-RAMP gamma ramp` 与 `DSP-CLR-RAMP target gamma` 两节全过，最后一行 `RESULT: PASS`。

## 用户态单测

`GammaCaps_test.cpp` 核对控制点数 1025、首末位置 0.0 与 1.0、第 i 点是 i/1024、逐点严格递增，以及容量少一项时一项也不写。Windows 下位置表的容量按 SDK 结构 `DXGI_GAMMA_CONTROL_CAPABILITIES.ControlPointPositions` 的项数取（`sizeof` 相除，同 `DxgiFns.cpp`），非 Windows 用 1025 项字面量。注册名是 `d3d10umd_gamma_caps`，注册在 `src/panfrost/lib/kmod/meson.build`，只在 x64 host 且开了单测时构建。

```
pwsh -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-s13color -BuildDir mesa\build\s13color-x64
```

结果：全部单测通过，输出里有一行 `40/50 panfrost - mesa:d3d10umd_gamma_caps         OK`，单测程序自己打印 `d3d10umd_gamma_caps: all passed`。

> 注意：上述命令中的 `-Src` 与 `-BuildDir` 按实际 mesa 源码树与构建目录替换。

## 验证记录

无：本模块只有主机与用户态单测，未单独上板验证。
