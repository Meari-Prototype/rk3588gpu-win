# 扫描变换与前缓冲渲染的测试

## 单元测试

| 测试 | 覆盖什么 |
|---|---|
| `d3d10umd_scanout_caps` | `ScanoutCaps.h` 的判定：六条次序各一组，以及"前面的条件优先"（没有 KMT 分配的 AFBC 资源按"没有分配"、越界的 AFBC 资源按"越界"、越界又没分配按越界、没分配又不可扫描按"没有分配"、句柄为空时不看其余条件）；开发板实测的 dwm 主表面原样输入（`B8G8R8A8_UNORM` 格式 87、AFBC 修饰符 `0x0800000000000051`、子资源 0、`VidPnSourceId` 0、`PlaneIdx` 0）得 `flags=0x4`，同一资源线性布局得 0，应用的可显示缓冲与主表面同组资源字段结果相同；`R10G10B10A2_UNORM` 线性得 0 且原因是"不能扫描"，同格式 AFBC 得 4；AFBC 族的其它修饰符（带 SPLIT、TILED）得 4，非 ARM 厂商号与 `DRM_FORMAT_MOD_INVALID` 按线性（32 位 RGB 可预测，10 位不能扫描）；`VidPnSourceId` 取 0、1、`0xFFFFFFFF` 与 `PlaneIdx` 取 0、1、2、`0xFFFFFFFF` 的全部组合结果只随资源变；`DXGI_FORMAT_UNKNOWN`（0）在两种布局下都按"不能扫描"；子资源范围按 mip 数 × 层数（2 × 3 的 0～5 通过、6 越界，层数为 0 按单层，mip 数为 0 时任何子资源都越界）；修饰符 × 格式矩阵里标志只出现 0 与 4、从不含要求变换的两位，且两个分支都走到；`pFlags` 为空时回 `pFlags is NULL`、不写标志 |

- 单测只覆盖纯函数。两个入口的 DDI 参数转交、资源字段取值、日志与提交渲染要 WDK 头、`pipe_context` 与开发板，不在这里。
- 单测里 AFBC 一侧用开发板实测的取值，线性一侧开发板上没有调到，按 SDK 枚举输入（`DXGI_FORMAT_UNKNOWN` 与 `D3DWDDM2_6DDI_SCANOUT_FLAG_NONE`，两者都是 0）。
- 单测在 `src/panfrost/lib/kmod/meson.build` 登记为 `d3d10umd_scanout_caps`，只在 x64 host 上运行，原因同该目录其它 d3d10umd 纯逻辑单测（不是所有档都产出本目录的单测目标）。

## 怎么运行

在带 x64 单测档的构建目录上只编译并只运行这一项：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -BuildDir <构建目录> -Target d3d10umd_scanout_caps_test
<构建目录>\src\panfrost\lib\kmod\d3d10umd_scanout_caps_test.exe
```

- 通过时末行 `d3d10umd_scanout_caps: all passed (<n> checks)`，退出码 0。
- 也可以 `meson test -C <构建目录> d3d10umd_scanout_caps`。
- 改了 `ScanoutCaps.h` 的判定时，同一构建目录里的 `d3d10umd_umd_policy_test` 与 `d3d10umd_afbc_primary_test` 一并运行：可扫描格式与 AFBC 族判据与它们共用。

## 开发板判据

- 装包含本模块的驱动包后，在会话 1 运行 `d3d11probe -dflip` 与 `d3d11probe -mpo -seconds 6 -hold 2`，取 dwm 的用户态日志。
- 判据：dwm 日志有 `QueryScanoutCaps #1: … flags=0x4 … reason="afbc: superblock rows are fetched ahead of the scan line"`，行里的 `format=87`、`modifier=0x800000000000051`；没有 `PrepareScanoutTransformation` 开头的行；两个探针的 `RESULT` 都是 `fail=0`。
- 线性资源一侧在开发板上没有出现，不设判据。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-28 | 本机（未上板） | `d3d10umd_scanout_caps: all passed (410 checks)`；同次运行 `d3d10umd_umd_policy` 7967 checks、`d3d10umd_afbc_primary` 887 checks 全过；ARM64 D3D 用户态驱动构建通过 |

