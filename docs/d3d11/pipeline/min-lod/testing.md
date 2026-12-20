# 资源最小细节级别的测试

本文件写换算的单元测试、探针判据与验证记录。设计见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 单元测试

两步换算与空白集判定在纯逻辑头 `pan_min_lod.h`，单测是 `src/panfrost/lib/tests/test-min-lod.c`（测试名 `panfrost_min_lod`，注册在 `src/panfrost/lib/meson.build`），不依赖设备：

| 用例组 | 输入 | 判据 |
|---|---|---|
| 资源空间换视图空间 | 全链视图（第一级 0）、带第一级的视图；探针的组合值 0、1、1.5；负数与 NaN | 差掉视图第一级；不高于第一级回 0；负数与 NaN 回 0 |
| 过描述符编码域 | 0.5、1、1.5（8 位小数精确可表达）；越视图最后一级；NaN | 定点值精确落位；超出夹到视图最后一级；NaN 归 0 |
| 两步串联 | 上面两步的组合 | 串联结果与分步一致 |
| 空白集（`pan_min_lod_is_blank`） | 3 级视图的 0、2、2.5、4、1e30；1 级视图的 0、0.5、2；负数与 NaN；规范 5.8.5 的 5.1（6 级视图与 7 级视图） | 大于视图最后一级才算空白集；边界与描述符夹取同处；负数与 NaN 不算 |
| 空白集的 swizzle 改写（`pan_min_lod_blank_swizzle`） | 四分量都读通道；含常量分量（0 与 1）；深度视图的 R 复制到四分量 | 读通道的分量换成常量 0；常量分量保留 |

运行方法：编含 panfrost 的 x64 档后经 `meson test`（套 `panfrost`）运行，或在构建目录直接运行 `panfrost_min_lod_test.exe`；结果同[间接绘制 › 单元测试](../indirect-draw/testing.md#单元测试)的判法（`Ok` 数不减、`Fail 0`）。

## 探针

`fl11probe -pipe` 的 `min_lod` 子测试：三级 mipmap 纹理（建时带 `D3D11_RESOURCE_MISC_RESOURCE_CLAMP`，见下节），资源值 0、1、1.5 与采样器值 0、2 共六种组合，整幅与"按语义"或"资源值不生效"两种预测之一逐像素比对（容差 1，判据明细见[曲面细分与几何的探针](../../validation/probe-tess-gs/README.md)）。运行方法同[间接绘制 › 探针](../indirect-draw/testing.md#探针)；开发板判 `RESULT` 行 `fail=0` 且 `fl=11_0`。

判据分两侧：

- 本项目的设备（既不 `-warp` 也不 `-swdll`）只认"按语义"分支：资源值 1.5 × 采样器值 0 的组合采到级 1 与级 2 的混合色，即证明描述符的 Minimum LOD 夹的是计算出的 LOD、小数取值生效。走"资源值不生效"分支判 FAIL，细节行打出区域 4 实际采到的像素与两种预测的像素。
- `-warp`（参照设备）与 `-swdll`（电脑上的软件屏链）两侧各自判，各自收"按语义"或"资源值不生效"之一：带位的参照设备按语义生效，软件屏（softpipe）本来不改采样、只能走"不生效"，两侧可以采用不同的分支，因此这两档不要求两侧逐像素一致。

现有六种组合都在三级视图的范围内，**空白集（下限越过最后一级）没有组合**：探针要加一档资源值 5.1（三级视图的最后一级是 2），判据是同一次绘制的整幅颜色为 0（RGB 与 alpha 都 0，因为视图 swizzle 四分量都读通道），`-warp` 侧同一档给出的结果用来核对 alpha 是否也是 0——这一档要改探针负载与预测表，见[曲面细分与几何的探针](../../validation/probe-tess-gs/README.md)。

## 运行时的调用条件

运行时只在资源带 `D3D11_RESOURCE_MISC_RESOURCE_CLAMP`（`0x80`，`[SDK: um/d3d11.h:1256]`）时调 `pfnSetResourceMinLOD`；不带这一位时 `ID3D11DeviceContext::SetResourceMinLOD` 在运行时里被丢掉。依据是同一份探针负载只改这一位的两次运行（电脑，`fl11probe -warp -pipe`，纹理的其余字段不变）：

| 纹理的 `MiscFlags` | `min_lod` 的关键行 |
|---|---|
| `0` | `TEST min_lod PASS SetResourceMinLOD not honoured by this device: image matches sampler-only prediction` |
| `D3D11_RESOURCE_MISC_RESOURCE_CLAMP` | `TEST min_lod PASS SetResourceMinLOD honoured: max(resource, sampler) per region` |

参照设备（WARP，未改动的微软用户态驱动）带位时按语义生效，说明"不生效"是运行时丢掉调用造成的，不是参照设备不实现。本驱动一侧同一结论：`-swdll` 整链开详细日志时，不带位的资源零条入口行；带位的资源有 `SetResourceMinLOD: hResource=… minLOD=… panfrost=0` 一行。

## 已知限制

- 下限越过 SRV 覆盖范围时按规范返 0（空白集，描述符 Swizzle 的常量 0）；仍有的偏差在下限**没有**越界的那一档：`ld` 读下限以下的级按夹到下限那一级取值（规范要越界返 0），空白集的比较采样（PCF）按常量 0 参与比较。见 [design.md](design.md) 的"语义与取值域"。
- 域外取值（小于 0、非数、大于级数）没有参照设备的实测可引：参照设备带位后按语义生效的是 0、1、1.5 三档，域外取值未测；取值依据只有规范（[design.md](design.md) 的"语义与取值域"）。
- 本机软屏链（`-swdll`）上入口调到了（日志有入口行，`panfrost=0`），但 softpipe 的采样没有资源级下限，`min_lod` 子测试在软屏上走"资源值不生效"分支；生效路径的实测以板上 panfrost 路径为准。

## 验证记录

| 日期 | 环境 | 结论 |
|---|---|---|
| 2026-11-03 | 电脑，mesa 单测 x64 档 | `panfrost_min_lod` 通过，全库 `Ok 97 / Fail 0 / Skipped 1`（93 项加四项） |
| 2026-11-03 | 电脑，`-warp -pipe` | `min_lod` PASS（WARP 走"不生效"分支），`pass=10 fail=0`；复测一致 |
| 2026-11-03 | 电脑，D3D 用户态驱动三架构构建 | arm64、x64、x86 三次退出码 0，改动与新建文件 0 警告 |
| 2026-11-03 | 电脑，`-swdll` 整链（x64 用户态驱动，`RK_UMD_FL11=1`） | `min_lod` PASS（走"不生效"分支，与 WARP 一致）；入口行未达用户态驱动（原因见 [reference.md](reference.md) 的"运行时的调用条件"） |
| 2026-11-06 | 电脑，`fl11probe -warp -pipe`（纹理带 `RESOURCE_CLAMP`） | `min_lod` PASS：两侧都是 `max(resource, sampler)`，`RESULT pass=10 fail=0 skip=0` |
| 2026-11-06 | 电脑，`-swdll` 整链（x64 用户态驱动 `20261106-020337-x4umd`，`RK_UMD_FL11=1`，详细日志） | `min_lod` PASS：被测侧 `sampler-only`（软屏不改采样），参照侧 `max(resource, sampler)`；用户态驱动日志 6 条入口行（`minLOD=0、0、1、1、1.5、1.5`，`panfrost=0`） |
| 2026-11-06 | 电脑，`-swdll` 整链，带位与不带位的两张纹理各调两次 | 只有带 `RESOURCE_CLAMP` 的那两张有入口行（`D3D11.1 DDI device`、`using the D3D11.1 DDI device funcs table` 两行确认接口与函数表都满足） |
| 2026-11-06 | 开发板，包 30.0.1106.355，`RK_UMD_FL11=1` | ARM64 与 x64 版 `fl11probe -pipe` 都是 `pass=10 fail=0`；`min_lod` 走"按语义"分支（`SetResourceMinLOD honoured`），日志有 `panfrost=1` 的入口行。描述符写入行没有加详细日志重跑，未核 |
| 2026-11-07 | 开发板，包 30.0.1106.2320，`RK_UMD_FL11=1`、`RK_UMD_VERBOSE=1` | ARM64 与 x64 版 `fl11probe -pipe` 都是 `pass=10 fail=0 skip=0`，`min_lod` 走"按语义"分支。用户态驱动日志有 `minLOD=0、1、1.5`、`panfrost=1` 的入口行；标准错误有两行描述符写入：`Minimum LOD 1 written as 256`、`Minimum LOD 1.5 written as 384`（8 位小数定点）。"入口 → 资源 → 描述符"已通 |
| 2026-12-12 | 电脑，mesa 单测 x64 档 | `panfrost_min_lod` 加"空白集判定与 swizzle 改写"两组用例后 `OK`（`Ok 1 / Fail 0`）；`pan_texture.c` 按 v4～v13 八个架构单文件编译 `RESULT: OK`。空白集的上板核对待探针加一档（见"探针"）。 |
