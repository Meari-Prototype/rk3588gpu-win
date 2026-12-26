# 直接翻转与多平面能力的参考

上级：[直接翻转与多平面能力](README.md)。三个叠加入口为什么按内核回答、适配器与显示源怎么取、候选为什么只要三项，见 [design.md](design.md)；三处规则的对应见 [platform.md](platform.md)。

## 入口

三个叠加入口在 DXGI 表 1.4 与 1.6.1 的槽 11、12、19，实现在 `src/panfrost/d3d12/d3d12_dxgi.c`，装表在呈现区（`d3d12_present_area.c`）。原型与参数结构见 [DXGI 函数表](../dxgi-ddi/design.md)的同一节。

| 入口 | 槽 | 原型 | 本模块的回答 |
|---|---|---|---|
| `pfnGetMultiplaneOverlayCaps` | 11 | `HRESULT ( __stdcall * )(DXGI_DDI_ARG_GETMULTIPLANEOVERLAYCAPS *)`；入参是 `hDevice`、`VidPnSourceId` 与按值交回的 `MultiplaneOverlayCaps` [SDK: um/dxgiddi.h:432-437] | 查询内核的每源能力，报 `min(MaxPlanes, MaxRGBPlanes)`（上限 8）与 1 个能力组；取不到内核回答时报 0 个平面与 0 个能力组 |
| `pfnGetMultiplaneOverlayGroupCaps` | 12 | `HRESULT ( __stdcall * )(DXGI_DDI_ARG_GETMULTIPLANEOVERLAYGROUPCAPS *)`；入参多一个 `GroupIndex` [SDK: um/dxgiddi.h:439-445] | 与能力查询同一次内核查询：组 0 写平面数、两个倍率、换算后的能力位与 0 立体能力；组号越界或没有能力组时五项写 0 |
| `pfnCheckMultiplaneOverlayColorSpaceSupport` | 19 | `HRESULT ( __stdcall * )(DXGI_DDI_ARG_CHECKMULTIPLANEOVERLAYCOLORSPACESUPPORT *)`；入参是格式、`D3DDDI_COLOR_SPACE_TYPE` 与 `BOOL` 出参 [SDK: um/dxgiddi.h:541-548] | `Supported=FALSE` 并写一行原因 |

`hDevice` 只进日志，本模块不解引用设备对象。

## 纯函数

全部在 `src/panfrost/d3d12/d3d12_present_rules.h`（header-only，`static inline`）。不写日志、不读模块状态，x64 档在电脑上单测。

| 名称 | 入参 | 返回值 |
|---|---|---|
| `d3d12_present_mpo_caps` | 内核查询是否成功、`MaxPlanes`、`MaxRGBPlanes` | `struct d3d12_present_mpo_caps`：平面数与能力组数 |
| `d3d12_present_mpo_source_ok` | 源号、适配器的显示源个数 | 源号是否在范围内 |
| `d3d12_present_mpo_overlay_format` | 格式 | 是否报 `MULTIPLANE_OVERLAY`（三族九个成员） |
| `d3d12_displayable_direct_flip_class` | 可显示计划、原因串出参 | `enum d3d12_displayable_flip_class` |
| `d3d12_displayable_flip_class_name` | 类别 | 类别的名字（英文） |

`struct d3d12_present_mpo_caps` 的两个字段：`max_planes`（折算后的平面数）、`num_capability_groups`（能力组数）。

### 直接翻转候选的判定

`d3d12_displayable_direct_flip_class(const struct d3d12_displayable_plan *plan, const char **reason)`。

| 次序 | 条件 | 字段与取值 |
|---|---|---|
| 1 | 计划本身可显示 | `plan != NULL` 且 `plan->displayable` |
| 2 | dwm 的询问对这份缓冲回 `TRUE` | `pan_wddm_dflip_check(&r, &r, 0).supported`，`r = d3d12_displayable_dflip_resource(plan)`：格式、宽高与行距取 `plan->surface`，修饰符取 `plan->surface.Modifier`，mip、层数、采样数取表面描述，`target` 为 2，`present` 与 `has_allocation` 为真 |
| 3 | 分配私有标志是 0x21 | `plan->priv_flags` 等于 `RKG_ALLOC_PRIV_F_DISPLAYABLE | RKG_ALLOC_PRIV_F_NO_CPU_VISIBLE` |
| 4 | 表面描述过内核的校验 | `RkgSurfValidate(&plan->surface, plan->size, &surface, &why)` 为真 |

返回值是 `enum d3d12_displayable_flip_class` 的两个取值：

| 取值 | `d3d12_displayable_flip_class_name` | 含义 |
|---|---|---|
| `D3D12_DISPLAYABLE_FLIP_CLASS_DISPLAYABLE` | `displayable allocation` | 能作直接翻转的候选；`*reason` 写 `NULL` |
| `D3D12_DISPLAYABLE_FLIP_CLASS_OTHER` | `other` | 不能作候选；`*reason` 指向第一项不合格的原因串 |

原因串是静态字符串（英文）；`reason` 出参可以为空，为空时不写出参。可显示格式在这三项下的结果：

| 格式 | 布局（对照档） | 私有标志 | 结论 | 不合格的项 |
|---|---|---|---|---|
| `B8G8R8A8_UNORM`（87）、`_SRGB`（91） | AFBC | 0x21 | `displayable allocation` | — |
| `R8G8B8A8_UNORM`（28）、`_SRGB`（29） | AFBC | 0x21 | `displayable allocation` | — |
| `R10G10B10A2_UNORM`（24） | AFBC | 0x21 | `displayable allocation` | — |
| `R16G16B16A16_FLOAT`（10） | 线性 | 0 | `other` | 第 2 条：`format is not scannable with this layout (10-bit needs AFBC)` |

`linear` 档的 8 位格式结论不变（私有标志仍是 0x21，行距按线性重算），10 位格式按线性建时停在第 2 条；`plain` 档停在第 3 条；`primary` 档只改分配的 `PRIMARY` 位与显示源号（恒为 0），结论不变。

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 可显示资源建成 | `displayable resource:` 行末尾的 `direct flip=<类别>`；不合格时 `direct flip=other (<原因串>)`，原因串取上表的四项之一或 `RkgSurfValidate` 的原因 |
| 叠加能力查询成功 | `pfnGetMultiplaneOverlayCaps: kernel max_planes=… -> MaxPlanes=… NumCapabilityGroups=…`（前 8 次） |
| 叠加能力取不到 | `pfnGetMultiplaneOverlayCaps: reporting 0 planes: <原因> (nt=…)`（每种情形一次） |
| 组能力成功 | `pfnGetMultiplaneOverlayGroupCaps: kernel overlay_caps=… -> GroupIndex=… NumPlanes=… OverlayCaps=…`（前 8 次） |
| 组能力取不到 | `pfnGetMultiplaneOverlayGroupCaps: reporting 0 planes: <原因>`、`… 0 planes: GroupIndex=…` 或 `… 0 planes: the kernel reports max_planes=…`（每种原因一次） |
| 显示适配器 | kmod 的 `pan_wddm_kmod: display adapter is adapter[…] … luid=…`（每台进程第一次） |
| 颜色空间核对 | `pfnCheckMultiplaneOverlayColorSpaceSupport: unsupported: Format=… ColorSpace=… … Supported is written FALSE`（每台进程第一次） |

口径：拒绝写出对象、字段与取值，同一原因只写第一次、之后只计数。`displayable resource:` 行的其余字段，以及这一行写在纹理建成行之后的什么位置，见[可显示资源](../displayable/reference.md)。

## 单测

| 名称 | 文件 | 测什么 |
|---|---|---|
| `D12-PRES-DFLIP` | `src/panfrost/d3d12/tests/d3d12_dflip_rules_test.c` | 候选的判定：六个格式 × 四种尺寸、三种不合格情形、线性档与 primary 档、类别名，以及同一份计划交给共用询问 `pan_wddm_dflip_check` 时 dwm 看到的字段与回答（含修饰符不同与 `IMMEDIATE` 的对端） |
| `D12-PRES-DXGI` | `src/panfrost/d3d12/tests/d3d12_dxgi_test.c` | 三个叠加入口经表调用（见 [DXGI 函数表](../dxgi-ddi/design.md)） |
| `D12-PRES-FLIP (rules)` | `src/panfrost/d3d12/tests/d3d12_present_rules_test.c` | 平面数的折算、组能力的能力位换算（逐位与内核的 0x54）、源号范围与 `MULTIPLANE_OVERLAY` 的格式表 |

三个都在套件 `d3d12` 里。`D12-PRES-DFLIP` 不建设备，直接 include 纯函数头；dwm 的询问（D3D 用户态驱动 `Resource.cpp` 的 `CheckDirectFlipSupport11_1` 经 `UmdPolicy.h` 的 `CheckDirectFlipSupportFor`）与本模块调同一个 `pan_wddm_dflip_check`（mesa 的 `src/panfrost/win32_umd_common/pan_wddm_display.h`），用例直接调用它，不另抄一份。用例的取值与核对见 [testing.md](testing.md)。

命令：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir mesa\build\pres-x64
```
