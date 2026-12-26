# 可选资源入口的测试

本文件写纯逻辑的单测、函数表计数、探针 `d3d9probe -ropt` 与开发板判据。入口本身要设备对象、pipe 与运行时结构，单测只覆盖判定；入口的行为靠上板日志与探针的读回判。

## 单元测试

单测是 `D3D9ResOpt_test.cpp`，程序名 `d3d10umd_d3d9_resopt_test`，注册在 `src/panfrost/lib/kmod/meson.build` 的 `panfrost` 套件，只在 x64 主机档运行。八组输入：

| 组 | 输入 | 对照物 |
|---|---|---|
| 复制标志位 | `NoOverwrite` 0x00000001、`Discard` 0x00000002、`BoxValid` 0x01000000，以及两个保留区间与 `BoxValid` 不相交 | 与 SDK 头的位值逐项相同；保留位不改变 `BoxValid` 的含义 |
| 整面上传 | 64×64 单层 A8R8G8B8、行距 256，`BoxValid` 为 0 与给一个合法整面框；16×16×4、行距 64、层距 1024；64×64 的 DXT1、行距 128 | 目的框由尺寸填；源字节数分别为 16384、4096、2048 |
| 带框上传 | 64×64 A8R8G8B8 的框 (8,4)-(40,20)、行距 256；R5G6B5 的框 (0,0)-(16,8)、行距 32；框 (60,60)-(64,64)；空框、零高度、零层；越过右边或底边一个像素、层数超一层 | 源字节数分别为 3968、256、3×256+16；空框与零高度、零层报 `box-order`；越界报 `box-range` |
| 块对齐 | 64×64 DXT1 的框起点 (2,0)；终点 10（不是块边界也不是边长）；6×6 的 mip 用框与整面；未压缩格式的任意像素框 | 前两种报 `block-align`；6×6 按 2×2 个块算得 32 字节；未压缩格式不受块对齐约束 |
| 缓冲 | 4096 字节、框 [256,2304)、每像素字节数故意取 64；整面；空区间与 `[4000,4097)` | 框的源字节数为 2048、整面 4096；每像素字节数不参与，缓冲只用 `width`；空区间报 `box-order`、越界报 `box-range` |
| 丢弃范围 | 首子资源 0 与 1、个数 0～3、子资源数 0～3；7 级 4 层（28 个子资源）的首子资源 24 取 4 与 5 | 个数为 0、首子资源越界、范围越过末尾都拒绝；`24,4,28` 合格、`24,5,28` 拒绝 |
| 单色卷积核 | 宽高 0、1、3、5、7、8、0xFFFFFFFF 的组合 | 1×1～7×7 合格；0、8 与 32 位顶端拒绝 |
| 按位合成 | 底稿；源或目的为空、两个句柄相同；矩形数 0、0xFFFF、0x10000、0xFFFFFFFF；操作 1～4、0、5、0x7FFFFFFF、0xFFFFFFFF；多项同时不合 | 只有前五类中的合格项通过；多项不合时按源句柄、目的句柄、同资源、矩形数、操作的次序报第一个字段名 |

- 运行：`d3d10umd_d3d9_resopt_test.exe`，通过时末行 `d3d10umd_d3d9_resopt_test: PASS (0 checks failed)`，有失败时每项一行 `FAIL 文件:行: 条件` 并以非 0 退出。
- 真实输入：D3D9 一侧的四个入口尚未在开发板上收到调用，现有日志里没有它们的未实现行。单测的取值按 SDK 头写：`BoxValid` 与 `NoOverwrite`、`Discard` 的位值；缓冲的字节偏移；压缩格式的 4×4 块；矩形数上限 `D3DCOMPOSERECTS_MAXNUMRECTS`；操作的哨兵值 `D3DDDICOMPOSERECTS_FORCE_UINT`。`BoxValid` 为 0 的那一组用全 `0xdeadbeef` 的框，形态是运行时的框未初始化。开发板收到调用后，把实收的目的框、行距与标志补进本文件与单测。
- 函数表计数由 `d3d10umd_d3d9_functable_test` 断言：`FUNC_COUNT` 140 项、`FUNC_NOTIMPL_COUNT` 23 项，四个成员逐个断言处置为 `FUNC_REAL` 且实现函数名在各处唯一。本模块的函数表里未实现的入口计 23 项。

## 上板测试

探针是 `d3d9probe -ropt`：在 D3D9 选中适配器对应的 DXGI 适配器上建一个功能等级 9_3 的 D3D11 设备（被测侧；开发板实测它走 D3D11 驱动接口，不经 10Level9 层，见 [README.md](README.md) 的"谁会调这四个入口"），另建一个同等级的 WARP 设备作参照。不显示窗口、不交帧，纹理与缓冲都是离屏资源；与 `-9on12`、`-warp` 互斥。运行：

```
d3d9probe -ropt
```

三个架构（ARM64、x64、x86）各运行一次，判据：

1. 末行 `RESULT pass=n fail=0 exit=0 mode=ropt`。
2. `ropt_update_full`：64×64 `B8G8R8A8_UNORM` 纹理整面写入行距 256、源数据 16384 字节，拷到 STAGING 后读回与图样逐字节相同。
3. `ropt_update_box`：同一纹理先整面写 0，再以框 (8,4)-(40,20) 写入 32×16 图样；行里 `src_bytes=3968`，读回框内是图样、框外全 0。
4. `ropt_update_buf`：4096 字节顶点缓冲的 `[1024,3072)` 写入 2048 字节图样，读回区间内是图样、区间外全 0。
5. `ropt_discard`：渲染目标先清成绿、调 `ID3D11DeviceContext1::DiscardResource`、再清成蓝，读回全蓝且 `GetDeviceRemovedReason` 为 0。丢弃之后、再清之前的内容不判。
6. `ropt_conv`：在 D3D9Ex 设备上记录 `D3DPTFILTERCAPS_CONVOLUTIONMONO`、`CheckDeviceFormat` 与 `CreateTexture` 的 `D3DFMT_A1`、`SetConvolutionMonoKernel` 的 1×1 与 7×7，一位纹理建成时再调一次 `ComposeRects`；这一项只记录、计入 pass，另以 `TestCooperativeLevel` 看前面的调用有没有留下设备错误。
7. 被测侧无法创建 9_3 设备时第 2～5 项记 `SKIP reason=no_9_3_device`，并写清原因：说明功能等级 9_3 的设备没有落到 D3D9 驱动接口，见 [README.md](README.md) 的"谁会调这四个入口"。

- 探针各子测试的输入、输出行格式与画面上不出现内容的说明见 [探针的 `-ropt` 一节](../../testing/d3d9probe/README.md)。
- 电脑上（NVIDIA GeForce RTX 4070 SUPER 为被测侧、WARP 为参照侧）末行 `RESULT pass=6 fail=0 exit=0 mode=ropt`；`ropt_conv` 一行 `convmono=0`、`check_a1=0x8876086a`、`conv_1x1` 与 `conv_7x7` 与 `create_a1` 都是 `0x8876086c`、`compose=not-run`、`tcl=0x00000000`，一位纹理无法创建时行末写 `SKIP-NOTE reason=a1_not_creatable`。这五个返回值与应用层的格式、能力位一致，见 [README.md](README.md) 的"一位格式与单色卷积为什么不做"。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D9-RES-OPT[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。`ropt` 一片在每个探针架构上运行上一节的 `d3d9probe -ropt`（环境变量 `D3D10UMD_D3D9_TRACE=1`），除第 1～5 条外，还按探针的进程号取用户态驱动日志：至少一行 `D3D9 UpdateSubresourceUP #<n>: …` 与一行 `D3D9 discard: … -> S_OK …`，没有 `E_NOTIMPL` 行。这两类行回答四项是否落到 D3D9 驱动接口；9_3 设备若走 D3D11 驱动接口，这两类行不出现，切片不通过。`ropt_conv` 与日志里的卷积、按位合成行只记录。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9Resource.cpp`、`mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9ResOpt.h`、`mesa:src/gallium/frontends/d3d10umd/d3d9/D3D9FuncTable.h` | — |
| `ropt` | 切片 | `D9-RES-OPT:ropt` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-26 | 30.0.1126.737 | 判据满足：`d3d9probe -ropt` 在 ARM64、x64、x86 上都是 `RESULT pass=6 fail=0`；`ropt_conv` 一行 `convmono=0`、`check_a1=0x8876086a`、`tcl=0x00000000`，行末 `SKIP-NOTE reason=a1_not_creatable`，与电脑上的读数相同 |
| 2026-11-26 | 30.0.1126.737 | D3D9 用户态驱动日志没有 `unsupported … E_NOTIMPL` 行 |
