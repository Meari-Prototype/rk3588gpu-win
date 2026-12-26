# 统一内存与默认资源映射 › 测试

本文写类型 145、带 CPU 访问标志的默认缓冲与默认纹理的布局怎么测、判据是什么、已知限制。

## 单元测试

`UmdPolicyCaps_test.cpp`（第 18d 节）与 `UmdPolicyResource_test.cpp`（第 34、35 节）三节：

- 第 18d 节：类型 145 进 2.0 的能力类型表，`DataSize` 取 0、3、4、8、12、16、96、104、232 逐个核字数与取值（`UMA=1`、`CacheCoherent=0`；`DataSize` 为 0 或 3 时一个字段都不写）；128～158 与 200 逐个输入时两个纯函数的应答范围互不重叠（145 只由 `Wddm20CapsAnswer` 回答）。
- 第 34 节：`MappableDefaultVerdictFor` 逐值。真实输入取三份建资源参数（见 [设计](design.md) 的表）：电脑上 `-swdll 13` 运行 `opt_map_buf` 时运行时送的 SRV + CPU 写、UAV + CPU 读两份，以及开发板上 Edge 的 D3D11 后端送的一份（`BindFlags=0x100`、`MiscFlags=0x20`、`MapFlags=0x3`、缓冲、单采样）。`MapFlags` 取 0、1、2、3、4、`0x80000000`、`0xFFFFFFFF`；`Usage` 取 0～4 与表外值；维度取 0～6 与 7；绑定位逐位（允许的两位、其余 14 位逐个、混用、全 1）；`MiscFlags` 取放行的 `0x20` 与 `0x40`、其余每一位逐个、全 1；采样数取 0、1、2、4、8 与 `0xFFFFFFFF`；判定次序（维度、`MISC`、绑定、采样）；拒绝文本逐条非空且互不相同。
- 第 35 节：`TextureLayoutVerdictFor` 与布局出参。
  - `TextureLayout` 的每个枚举值逐个输入：`UNDEFINED`（0）、`ROW_MAJOR`（1）、`STANDARD_SWIZZLE_64K_TILE`（3）、`DEVICE_DEPENDENT_SWIZZLE_0`（0x100），另把 0～0x110 的每个值逐个输入，表外值（0xFFFFFFFE）与"结构里没有这个字段"的 0xFFFFFFFF 各输入一次。
  - 真实输入取开发板上 dwm 的 `CreateResource`：`MiscFlags=0x0`、`BindFlags=0xa8`（`SHADER_RESOURCE | RENDER_TARGET | PRESENT`）、`Usage=0`、单采样、维度 3（`TEXTURE2D`）。低接口（0xFFFFFFFF）与 2.0 起的 `UNDEFINED` 都判 `NONE`，dwm 的交换链缓冲行为不变。
  - 带 CPU 访问标志的默认纹理：绑定位 32 位逐位、`MiscFlags` 32 位逐位、采样数 2 与 4；判定次序（`MISC`、绑定、采样）；不带 CPU 访问位时不查这三项。
  - 拒绝文本逐条非空且互不相同。
  - 线性布局的逐子资源出参：`LinearSubresourceLayout` 的第 0 层与第 1 层，层步长取 panfrost 给的 `PIPE_RESOURCE_PARAM_LAYER_STRIDE`（按给定值 4096、65536 落位），压缩格式的深度步长按块高算（BC1、BC3）。
  - 类型 156（`D3DWDDM2_2DDI_TEXTURE_LAYOUT_CAPS`，四个 32 位字）的 `DataSize` 取 0、3、4、8、12、16、20：只写放得下的字数，且全 0。

命令：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\a-x64
```

结果：`Ok: 119  Fail: 0  Skipped: 1`，`d3d10umd_umd_policy` 5240 项检查全过（条数不比起点少）。

## 探针

`fl11probe -opt` 的三项：

| 子测试 | 负载 | 判据 |
|---|---|---|
| `opt_caps` | 打印 `D3D11_OPTIONS1`、`OPTIONS2` 等 | 本项目设备的字段等于运行时按当前接口档与等级推出的值 |
| `opt_map_buf` | 带 CPU 访问标志的默认缓冲（SRV + CPU 写、UAV + CPU 读）：`Map` 写、计算着色器读后写、`Map` 读；另一份 UAV + CPU 读写、带 `BUFFER_ALLOW_RAW_VIEWS` 的默认缓冲：`Map` 写、`Map` 读 | 与 CPU 期望值逐字节相同，并与 WARP 逐字节相同 |
| `opt_map_tex` | `D3D11_TEXTURE_LAYOUT_ROW_MAJOR` 的 16×16 默认纹理：`Map` 写、经副本采样、`Map` 读 | 读回等于写入的值，并与 WARP 逐字节相同；WARP 不支持时只判本项目设备 |

`opt_map_buf` 在 `-swdll 13` 下运行（接口报到 1.3 之后运行时才放行 `MapOnDefaultBuffers`）：

```
$env:RK_UMD_FL11='1'; $env:RK_D3D10_FAKE_SCREEN='pan10'; $env:RK_UMD_DDI='13'
mesa\tests\out\x64\fl11probe.exe -swdll <x64 DLL> -opt -only opt_map_buf -fl 11_1
```

判据：`TEST opt_map_buf PASS`。

`opt_map_tex` 要 `MapOnDefaultTextures=1`，接口报到 2.0 之后才有；电脑上的 `-swdll` 整链在 2.x 接口无法创建设备（软件 KMT provider 缺 2.0 的回调），这一项在开发板上判：

```
$env:RK_UMD_FL11='1'; $env:RK_UMD_DDI='26'
mesa\tests\out\arm64\fl11probe.exe -opt -only opt_map_tex -fl 11_1
```

判据：`TEST opt_map_tex PASS ROW_MAJOR default texture map write -> sample -> map read, 1024 bytes identical`。

## 电脑实测

### 建资源参数

`-swdll 13` 运行 `opt_map_buf` 时，驱动日志的 `CreateResource11` 行显示运行时送来的两份参数（电脑实测）：

- 输入缓冲：`Usage=0`、`BindFlags=0x8`、`MapFlags=0x1`、`MiscFlags=0`、维度 1、单采样；
- 输出缓冲：`Usage=0`、`BindFlags=0x100`、`MapFlags=0x2`、`MiscFlags=0`、维度 1、单采样。

两份都收下，没有拒绝行。探针的 `BUFFER_ALLOW_RAW_VIEWS` 一项另建一份 `Usage=0`、`BindFlags=0x100`、`MapFlags=0x3`、`MiscFlags=0x20`、维度 1、单采样的默认缓冲；`-warp` 下运行时接受这组参数，开发板上 Edge 送来的也是同一组（见 [设计](design.md) 的表）。

### 默认纹理的建法限制

WARP 参照侧运行 `opt_map_tex` 时，带 CPU 访问标志的默认纹理只有 `BindFlags=0` 能建；任一绑定标志都回 `0x80070057`（`E_INVALIDARG`）。这条限制在运行时，不在驱动：驱动收不到带绑定标志的请求。探针因此经一份不带 CPU 访问的副本采样，记录见[探针 › `opt_map_tex`](../../validation/probe-fl/reference.md#opt_map_tex%20的数据与输出行)。

### 映射的次序

改前 `opt_map_buf` 的读回是 `0xFFFFFFFF`（输出缓冲的初始内容）。用固定值写入的计算着色器确认过：着色器确实执行、UAV 写入确实落到资源上，软件屏的 `Map(READ)` 路径看不到这次写；计算路径本身正常（暂存拷贝正确）。`GALLIUM_DRIVER=softpipe` 与在 `ResourceMap` 里加一次 `pipe->flush` 加 `fence_finish` 都不改变结果（加栅栏无效），确切原因未定，上板判。

## 已知限制

- 带 CPU 访问标志的默认纹理只支持不带绑定标志的请求。这是运行时的限制（电脑实测），应用要采样或当 UAV 用时先拷到一份普通资源。
- `opt_map_buf` 在电脑的 `-swdll` 上不通过：输出缓冲读回 `0xFFFFFFFF`，与"映射的次序"一节同因。开发板上的 panfrost 屏没有这个限制（`panfrost_ptr_map` 按 BO 等），这一项要在开发板上判。
- `opt_map_tex` 在开发板上随整组 `fl11probe -opt` 运行，不设 `RK_UMD_DDI`：[视口号与渲染目标层号](../vp-rt-index/testing.md)的切片 `D11-OPT-VPRT:opt` 在三个探针架构上各运行一次整组，要求全部子测试 `PASS`（没有 `FAIL` 与 `SKIP`），其中有 `TEST opt_map_tex PASS ROW_MAJOR default texture map write -> sample -> map read, 1024 bytes identical`。开发板上的接口档与 `MapOnDefaultTextures` 由同一次运行的 `opt_caps` 打印，缺省档是 `MapOnDefaultTextures=1`。

## 开发板切片

上面的板上判据写成同目录 `board-checks.psd1` 的切片 `map-tex`，由判据运行器 `tools\ci\board-run.ps1` 运行。切片运行 `fl11probe -opt` 组的两个子测试，各在自己的进程里：`-only opt_caps` 读能力，`-only opt_map_tex` 判纹理的映射。负载画在离屏纹理上再读回比对，不建窗口，屏幕上不画任何内容。探针进程设 `RK_UMD_ALLOW=fl11probe.exe`，不设 `RK_UMD_DDI` 与 `-fl`：开发板的缺省档报到 11_1、2.0（见上面“已知限制”的第三条）。

| 切片 | 运行 | 通过 |
|---|---|---|
| `map-tex` | 包里的探针各在自己的进程里运行 `-only opt_map_tex` 与 `-only opt_caps` | `opt_map_tex` 一项 `PASS`、末行 `RESULT pass=3 fail=0 skip=0 exit=0`；`opt_caps` 的读数行写 `MapOnDefaultTextures=1` 与 `UnifiedMemoryArchitecture=1`；两步的内核日志干净；没有 `opt_device` 行 |

- 读数行原文（`mesa/tests/fl11probe/fl11probe_opt.h` 的 `opt_caps_side`）：

  ```text
      opt_caps dut D3D11_OPTIONS2 TiledResourcesTier=%d MapOnDefaultTextures=%d StandardSwizzle=%d UnifiedMemoryArchitecture=%d
  ```

  判据 `maptex` 与 `uma` 从这一行取两个值，各判等于 1：`MapOnDefaultTextures` 由运行时在驱动报到 2.0 之后自己置 1（README 的“职责”），`UnifiedMemoryArchitecture` 由类型 145 的应答推出。
- 判据行原文（同文件的 `t_opt_map_tex`）：`TEST opt_map_tex PASS ROW_MAJOR default texture map write -> sample -> map read, 1024 bytes identical`；参照侧没有运行成功时末段换成 `dut only; ref <原因>`，两种都算通过（见[探针 › `opt_map_tex` 的数据与输出行](../../validation/probe-fl/reference.md#opt_map_tex%20的数据与输出行)）。
- 条数的出处：`-only` 只运行点名的项，两项框架自检 `device_created`、`compare_selfcheck` 仍然运行，单项的末行因此是 `pass=3`。`opt_caps` 的 `TEST` 行只记录（判据 `caps.items`）：能力字段的判据归功能等级与可选能力的模块，本片只取它打印的读数。
- 只运行包里的原生架构：布局的判定是纯函数（`UmdPolicy.h` 的 `TextureLayoutVerdictFor`），`ROW_MAJOR` 的建法与映射走 panfrost 同一份源码；三个探针架构的整组 `-opt` 已由[视口号与渲染目标层号](../vp-rt-index/testing.md)的切片 `opt` 各运行一次，本片判本模块自己的路径，取最省时的原生架构。
- 用时预算 30 秒：两个进程各约 9 秒（同组四个进程的切片 `opt-only` 在开发板实测 35.8 秒），建设备与退出占大半。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-10 | 30.0.1110.1831 | 三个架构 `fl11probe -opt -only opt_map_buf -fl 11_1`（`RK_UMD_ALLOW=fl11probe.exe`）都是 `RESULT pass=3 fail=0 skip=0`，`opt_map_buf` 两份缓冲（含带 `BUFFER_ALLOW_RAW_VIEWS` 的一份）读回 128 字节一致。Edge 的 WebGPU 兼容页（D3D11 后端，`--enable-unsafe-webgpu --use-webgpu-adapter=d3d11 --disable-gpu-sandbox`）`WEBGPU-COMPAT RESULT pass`，GPU 进程日志没有拒绝可映射默认资源的行。内核日志 E 0 |
