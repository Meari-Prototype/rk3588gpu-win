# 屏幕旋转：接口与日志

- 文档号：`DSP-TOP-ROT`。

本文件写本模块对外表现：DDI 的返回码、日志行、计数与开关。原理见 [design.md](design.md)，系统规则见 [platform.md](platform.md)。

## 返回码

| DDI | 条件 | 返回 |
|---|---|---|
| `DxgkDdiIsSupportedVidPn` | 任一条路径的字段不合格（旋转的偏移组合、2 起的缩放、Gamma 数据、其它颜色基准、源与目标组合） | `STATUS_SUCCESS` 加 `IsVidPnSupported = FALSE` |
| `DxgkDdiCommitVidPn` | 同上，任一处字段不合格 | 与拒因对应：旋转与缩放 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED`、Gamma `STATUS_GRAPHICS_GAMMA_RAMP_NOT_SUPPORTED`、颜色基准 `STATUS_GRAPHICS_VIDPN_MODALITY_NOT_SUPPORTED` |
| `DxgkDdiCommitVidPn` | 源宽高与目标有效区不符（四种旋转都要求相等） | `STATUS_GRAPHICS_INVALID_VIDEO_PRESENT_SOURCE_MODE` |
| `DxgkDdiUpdateActiveVidPnPresentPath` | 路径字段不合格 | 与 Commit 同一处校验，同一个码 |
| `DxgkDdiPresent` | `Flags.Rotate` 置位且 `GpuDisplay` = 1 | `STATUS_NOT_SUPPORTED` |
| `DxgkDdiPresent` | `Flags.Rotate` 置位但 `GpuDisplay` = 0（只开了 `Vop2Irq`） | 与没有旋转时相同：flip 类返回成功，其余返回 `NOT_SUPPORTED` |

字段的取值口径：

| 字段 | 接受 | 拒绝 |
|---|---|---|
| 旋转 | `UNINITIALIZED`（0）、`IDENTITY`（1）、`ROTATE90/180/270`（2/3/4）、`UNPINNED`（254）、`NOTSPECIFIED`（255） | 偏移组合（5 到 16）、其它取值 |
| 缩放 | `UNINITIALIZED`（0）、`IDENTITY`（1）、`UNPINNED`（254）、`NOTSPECIFIED`（255） | `CENTERED`（2）、`STRETCHED`（3）、`ASPECTRATIOCENTEREDMAX`（4）、`CUSTOM`（5）、`RESERVED1`（253） |
| Gamma | `UNINITIALIZED`（0）、`DEFAULT`（1）、`RGB256x3x16`（2）、`DXGI_1`（3） | 4 起（矩阵类型与不认识的取值） |
| 颜色基准 | `UNINITIALIZED`（0）、`SCRGB`（3） | 其它取值 |

Gamma 的 2、3 由 `SetTargetGamma` 装表（`RkgDispTargetGamma`）。

0、254、255 三个都是“未定”，不是删除或重复的意思：系统 pin 之前就是这样提的，拒掉等于拒掉整条路径 [SDK: d3dkmdt.h:906-966、:869-902]。

## 日志行

前缀 `disp.vidpn:`（`RKG_DISP_LOG_VIDPN`）。

提交成功后每个源一行：`#<n>` 是 Commit 序号，`rot` 是路径旋转换成 `D3DDDI_ROTATION` 的值（1 = Identity、2 = 90°、3 = 180°、4 = 270°），`target mask` 是这个源接到的目标位图：

```text
I disp.vidpn: commit: source 0 #2 1920x1080 stride 7680 fmt 21 rot 1 -> visible 1 target mask 0x1 (recorded, no hw action)
```

路径更新（`UpdateActiveVidPnPresentPath`）成功与失败各一行，成功那行带角度：

```text
I disp.vidpn: update path: 0->0 valid (rotation 90 degrees)
W disp.vidpn: update path: 0->0 invalid (rotation 5, status 0xc01e0337)
```

路径字段被拒时先一行写拒因，带 DDI 名（`is supported`、`commit`、`update path`）、路径、字段名与取值，再由那个 DDI 自己的行收尾：

```text
W disp.vidpn: is supported: path 0->0 field rotation = 5 rejected (status 0xc01e0337; later ones of this reason are only counted)
```

同一原因只写第一次。次数挂在 `IsSupportedVidPn` 的结束行上：

```text
W disp.vidpn: is supported: 1 path(s) -> supported 0 (status 0x00000000, rejects: rotation 13)
I disp.vidpn: is supported: 1 path(s) -> supported 1 (status 0x00000000)
```

`rejects:` 之后按“字段名 次数”列出所有拒因，没有拒绝时写 `none`。字段名是这十八个之一：`source id`、`target id`、`source->target pair`、`gamma ramp type`、`scaling`、`rotation`、`color basis`、`unknown path field reason`、`path count`、`topology`、`clone rotation`、`path scaling fit`、`source mode type`、`source mode color basis`、`source mode access mode`、`source mode pixel format`、`source mode size`、`pinned target mode`。

Commit 的尺寸核对失败时一行，之后还有一条 `commit: … -> status 0x…` 的总结行：

```text
W disp.vidpn: commit: source 0 1920x1080 does not match target 1080x1920 after 90 degree rotation, rejected
```

`is supported` 每条路径一行，写旋转原值、已 pin 的源模式宽高与目标有效区：

```text
I disp.vidpn: is supported: path 0->0 rot 2 (90 deg) src 1920x1080 tgt 1920x1080
I disp.vidpn: is supported: path 0->0 rot 254 (0 deg) src 0x0 tgt 0x0
```

`enum cofunc` 每条路径一行，写旋转原值、源与目标是“已 pin、本次加进去、pivot”、对应的宽高与桌面尺寸：

```text
I disp.vidpn: enum: path 0->0 rot 2 (90 deg): src pinned 1920x1080, tgt pinned 1920x1080, desktop 1080x1920
I disp.vidpn: enum: path 0->0 rot 254 (0 deg): src added 1 mode(s) first 1920x1080, tgt added first 1920x1080, desktop 1920x1080
I disp.vidpn: enum: path 0->0 rot 2 (90 deg): src pivot, tgt pinned 0x0, desktop 0x0
```

- `desktop` 是目标有效区按角度对换后的值（用户看到的分辨率）；`src` 的主表面尺寸不随角度对换，两者在转 90°/270° 时不同。
- 直通枚举与 `is supported` 一行会被 DMM 问十几次，转一次屏幕约 40 行；转 90°/270° 卡在系统侧时，靠这两组行判断系统手里是哪一组模式。

Present 收到 `Rotate` 位时一行（`RkgObs(RKG_OBS_PRESENT)` 限频：前 16 条逐条，之后每 256 条一条）：

```text
W ddi: Present #N rotate flags 0x80 context <ctx> -> STATUS_NOT_SUPPORTED (no driver-side rotation, composed by the system)
```

这一行属 Present 层，沿用 `ddi:` 前缀，与同文件其它 `ddi: Present …` 行一致（`driver/ddi_disp.c` 的 `RkgDxgkPresentStub`）。

## 计数

| 计数 | 何时加 | 日志字段 |
|---|---|---|
| `RKG_DISP.Present.RotateReject` | Present 带 `Flags.Rotate` 且 `GpuDisplay` = 1，返回 `NOT_SUPPORTED` | `rotate` |

停设备时 `RkgDiagLogCounters` 的 `disp present counts` 组里多一格 `rotate`。这一格只在 `GpuDisplay` = 1 时输出；只开了 `Vop2Irq` 时这一行与没有旋转时逐字相同：

```text
I ddi: <原因> disp present counts calls ... flip ... blt ... fill ... other ... rejected ... rotate 0
```

这个计数不进 0xE03：`RKG_DISP_STATE` 的布局不在本模块的文件里，要看它读这条日志。

## 注册表开关

本模块没有自己的开关。旋转随 `GpuDisplay` 生效：

| 名称 | 取值 | 缺省 | 生效时机 | 作用 |
|---|---|---|---|---|
| `Parameters\GpuDisplay` | 0/1 | 1 | `DriverEntry` 读一次，改后要重载驱动 | 1 = 报告显示源、挂显示 DDI，路径上才有旋转；0 = 不挂，系统看不到本适配器的显示路径 |
| `Parameters\Vop2Irq` | 0/1 | 0 | 同上 | 只开中断时 `Disp` 非空但 `GpuDisplay` = 0，Present 的旋转判断不生效 |

## 纯函数

| 函数 | 行为 | 返回 |
|---|---|---|
| `RkgDispCalcPathRotation(Rotation, *Degrees)` | 路径旋转值换成角度；`*Degrees` 先清零，支持时才写 | 1 = 支持，0 = 不支持 |
| `RkgDispCalcRotationPinned(Rotation)` | 旋转是否已 pin 成四种角度之一 | 1 = 已 pin |
| `RkgDispCalcRotateSize(W, H, Degrees, *OutW, *OutH)` | 计算桌面尺寸：90/270 对换宽高，0/180 原样；出参可空，不支持时一个都不写。不用于主表面 | 1 = 支持，0 = 角度不认识 |
| `RkgDispCalcRotationCheck(Rotation, SrcW, SrcH, TgtW, TgtH)` | 源宽高与目标有效区比对：四种旋转都要求相等；几何为 0 算不符 | `RKG_DISP_ROT_*`：0 合格、1 角度不支持、2 尺寸不符 |
| `RkgDispCalcPathFieldCheck(Gamma, Scaling, Rotation, ColorBasis, *Degrees)` | 四个字段的接受口径，三个 VidPn DDI 共用 | `RKG_DISP_PATH_FIELD_*`：0 合格、1 Gamma、2 缩放、3 旋转、4 颜色基准 |

五个函数在 `driver/dispout_calc.c`，原型在 `driver/dispout_calc_decls.h`。`RKG_DISP_ROT_*` 与 `RKG_DISP_PATH_FIELD_*` 的编码在纯头 `driver/dispout_calc.h`，驱动、纯函数文件与主机单测共用。

## DescribeAllocation 的旋转

`RkgDispDescribeRotation` 返回 -1（`0xFFFFFFFF`），系统据此跳过“描述分配的旋转与显示模式比较”那一项。日志里打印成 `rotation -1`。理由与依据见 [design.md](design.md#DescribeAllocation%20的旋转)。
