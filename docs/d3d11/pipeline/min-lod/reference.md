# 资源最小细节级别的参考

本文件写 `SetResourceMinLOD` 入口的行为、取值域的处理与日志行。设计（选定做法、数据流、语义依据）见 [design.md](design.md)。

## DDI 入口

| 入口 | 函数表槽 | 实现 |
|---|---|---|
| `pfnSetResourceMinLOD` | FL 11_0 设备函数表，11.0 新增段（`[SDK: um/d3d10umddi.h:2553]`） | `Resource.cpp` 的 `SetResourceMinLOD`，panfrost 侧的口是 `panfrost_resource_set_min_lod`（`pan_resource.c`） |

签名 `(D3D10DDI_HDEVICE, D3D10DDI_HRESOURCE, FLOAT MinLOD)`，返回 void。入口没有拒绝路径：运行时不核 `MinLOD` 的取值域，本驱动收下任何值。

## 运行时的调用条件

运行时只在资源建时带 `D3D11_RESOURCE_MISC_RESOURCE_CLAMP`（`0x80`，`[SDK: um/d3d11.h:1256]`）时调 `pfnSetResourceMinLOD`。不带这一位时 `ID3D11DeviceContext::SetResourceMinLOD` 在运行时里被丢掉，入口一次也调不到，资源上的值也从不改变采样。

- 参照设备实测：同一份探针负载只改纹理建时的这一位，本机 WARP 不带位时走"资源值不生效"分支（`TEST min_lod PASS SetResourceMinLOD not honoured by this device: image matches sampler-only prediction`），带位时走"按语义"分支（`TEST min_lod PASS SetResourceMinLOD honoured: max(resource, sampler) per region`）。两次运行的整幅像素与判定见 [testing.md](testing.md) 的"运行时的调用条件"。
- 本驱动实测（`-swdll` 整链，`RK_UMD_VERBOSE=1`）：入口行只出现在带位的资源上，不带位时用户态驱动日志零条入口行。
- 因此 `CreateResource11`（`Resource.cpp`）必须收下这一位，否则应用无法创建可夹的资源，入口永远调不到。这一位不往 10.x 结构转（`misc_pass11` 里没有它），10.x 接口没有对应的入口；`SHARED` 与这一位同时出现时仍按共享资源的清单回 `E_INVALIDARG`（判定在杂项位检查之前）。
- 位与入口都不分档：`D3D11_RESOURCE_MISC_RESOURCE_CLAMP` 与 `pfnSetResourceMinLOD` 都在 11.0 段，10.x 设备没有这一对。

## 行为

- 值记在 panfrost 资源对象上（资源 mip 空间的原值），与 BO 无关：BO 未建时同样收下。值变之后无需重绑任何对象——每次绘制取视图时比对缓存值，变了就重建该视图的纹理描述符（`panfrost_update_sampler_view`）。
- 生效点在 panfrost 纹理描述符的两处：Minimum LOD 字段（13 位无符号定点、8 位小数，可表达的最大值约 31.996；`src/panfrost/genxml/v10.xml` 的 `Texture` 结构），写入前经 `pan_min_lod.h` 两步换算（资源 mip 空间换视图 mip 空间——差掉视图第一级，再夹进描述符的编码域）；下限越过视图最后一级时改用同一描述符的 Swizzle 字段（每分量 3 位，值是常量 0），该视图的读取整体返 0。
- 采样时的下限是资源值与采样器值取大：采样器的 MinLOD 本来就在 SAMPLER 描述符里，硬件把两个描述符的夹子都套在计算出的 LOD 上，交集即 D3D 的 max。小数取值随三线混合生效（D3D11 规范 5.8.4）。
- 生效范围：经 SRV 的 `sample*` 与 `ld*` 都受夹。规范 5.8.7 限定资源 MinLOD 只作用于经 SRV 的访问；绑定成图像（UAV 路径）走同一个描述符建函数，是否实际受夹取决于图像访问不受 LOD 夹子影响这一硬件行为，未上板核实 `[推断]`。

## 取值域的处理

| 取值 | 处理 |
|---|---|
| `[0, 视图最后一级]` 内（含小数） | 按语义生效：下限即写入描述符的值 |
| 小于 0 | 按 0（不夹下限） |
| 非数（NaN） | 按 0（不夹下限） |
| 大于视图覆盖的最后一级 | 空白集（规范 5.8.5）：描述符的 Swizzle 把读通道的分量换成常量 0（`pan_min_lod.h` 的 `pan_min_lod_is_blank` / `pan_min_lod_blank_swizzle`），该视图的 `sample*` 与 `ld*` 读回 0；Minimum LOD 字段照写夹过的值，取值不再受它影响 |

取值域依据的说明见 [design.md](design.md) 的"语义与取值域"。

## 软件档

软件屏（`screen_cookie` 为空，softpipe）不调 panfrost 的口：softpipe 的采样没有资源级 min LOD，调用只记日志、不改采样，日志行带 `panfrost=0`。纯软件构建没有 panfrost 符号，链接的是 meson 只在这一档编入的 `PanfrostStubs.c` 空实现。探针的 `min_lod` 子测试在软件档上只能走"资源值不生效"分支；参照设备带 `RESOURCE_CLAMP` 时按语义生效，两档各自判、不要求一致。

## 日志行

| 日志行 | 含义 | 限频 |
|---|---|---|
| `SetResourceMinLOD: hResource=%p minLOD=%g panfrost=%d` | 资源句柄、收到的值、是否接了 panfrost 的口（软件档为 0） | 前 8 条全写，之后每 256 条一条（`SharedLogSlot`） |
| `panfrost: texture descriptor Minimum LOD %g written as %u (8 fractional bits) for resource %p, view first level %u (line %u)` | 视图描述符写进了非零的 Minimum LOD：写出的值（十进制与 8 位小数定点数的整数形式）、资源指针、视图第一级与这一行的计数 | 前 8 条全写，之后每 256 条一条 |

两条行的用途：第一条说明入口调到了、值记进了资源；第二条说明那次值已经落到视图描述符上（描述符在值变之后的下一次绘制重建）。两条都出现，才说明"入口 → 资源 → 描述符"这一段是通的；只有第一条时停在描述符重建之前。

第二条看不出空白集：空白集时 Minimum LOD 写的是夹过的值（等于视图最后一级），与"下限正好等于最后一级"那一档的日志一模一样。判断走的是哪一档看资源值与视图级数（下限 > 最后一级即空白集），或看画面对应区域是不是 0。

- 第一条走用户态驱动自己的日志（`C:\rock5t\tmp\d3d10umd-<pid>.log` 与调试输出），第二条是 panfrost 的信息行（MESA 日志，探针运行时的标准错误里可见）。
- 第二条只在描述符的值非零时写：资源 MinLOD 为 0（或换成视图空间后归 0）时描述符的字段就是 0，行为与不带本功能时相同。

## 开关与注册表

本模块没有注册表开关。入口在 11.0 段的函数表里，运行时按功能等级 11_0 才会调；上报由[功能等级测试开关](../../feature-level/reporting/README.md)控制。
