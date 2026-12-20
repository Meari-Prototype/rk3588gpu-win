# RGA 与 IEP 视频处理的参考

上级：[RGA 与 IEP 视频处理](README.md)。

本文件列 RGA3 写表库的格式表、DXGI 格式的换算、原因码与短词、拒绝的字段名、写表的头，以及 IEP2 写表库的寄存器、读回数据与缺省参数。各项取值的硬件依据见[外部事实：RGA3](../../../external/rk3588-video/rga3.md)，库的结构与判定次序见[设计](design.md)。

## 1. 格式表

读侧与写侧的四元组依次是"像素格式、存放方式、像素交换、YC 交换"，写进窗口读控制的 7:4、9:8、12、13 位与写出控制的同位。写侧为"不收"时这个格式只能作输入。

| 格式 | 枚举 | DXGI | 每像素字节 | 平面数 | alpha | 色度采样 | 读侧 | 写侧 |
|---|---|---|---|---|---|---|---|---|
| NV12 | `RGA3_FMT_NV12` | 103 | 1 | 2 | 无 | 4:2:0 | `0/1/0/0` | `0/1/0/0` |
| YUY2 | `RGA3_FMT_YUY2` | 107 | 2 | 1 | 无 | 4:2:2 | `1/2/0/1` | 不收 |
| B8G8R8A8 | `RGA3_FMT_B8G8R8A8` | 87 | 4 | 1 | 有 | 无 | `6/2/0/0` | `6/2/0/0` |
| B8G8R8X8 | `RGA3_FMT_B8G8R8X8` | 88 | 4 | 1 | 无 | 无 | `6/2/0/0` | `6/2/0/0` |
| R8G8B8A8 | `RGA3_FMT_R8G8B8A8` | 28 | 4 | 1 | 有 | 无 | `8/2/0/0` | `6/2/1/0` |

- 存放方式 1 是半平面（两个平面），2 是交错（一个缓冲）。
- YUY2 的写侧不收是本库的限制：写出的硬件有 4:2:2 的格式号，视频处理器的输出格式里没有 YUY2。
- `R8G8B8A8` 在写侧用像素格式 6 加像素交换 1：格式 6 在内存里的字节序是 B、G、R、A，交换 R 与 B 之后是 R、G、B、A。
- 视频处理器的输入与输出格式里的 P010、AYUV、R10G10B10A2、R16G16B16A16_FLOAT 不在表里，`rga3_format_from_dxgi` 对它们回 `RGA3_FMT_NONE`。

### DXGI 格式的换算

| DXGI 值 | 格式 |
|---|---|
| 103 | `RGA3_FMT_NV12` |
| 107 | `RGA3_FMT_YUY2` |
| 87 | `RGA3_FMT_B8G8R8A8` |
| 88 | `RGA3_FMT_B8G8R8X8` |
| 28 | `RGA3_FMT_R8G8B8A8` |
| 其余（含 0 与 104、100、24、10） | `RGA3_FMT_NONE` |

## 2. 表面核对的判据

| 项 | 判据 | 行的单位 |
|---|---|---|
| 格式 | 在格式表里；输出侧还要求写侧收 | — |
| 行距 | 16 的倍数、不超过 32768、不小于宽 × 每像素字节 | 字节 |
| 亮度地址 | 非 0、16 字节对齐、小于 `0xFFE00000` | 视频地址 |
| 色度地址 | 半平面格式时同上；单平面格式不核 | 视频地址 |

## 3. 原因码与短词

`rga3_reason_text` 把原因码换成一个短词，日志与单测用它；表外的取值回 `unknown`。

| 号 | 宏 | 短词 | 含义 |
|---|---|---|---|
| 0 | `RGA3_OK` | `ok` | 通过 |
| 1 | `RGA3_REJ_LAYERS` | `layers` | 层数不是 1 或 2 |
| 2 | `RGA3_REJ_FORMAT` | `format` | 格式不支持，或输出侧不收这个格式 |
| 3 | `RGA3_REJ_PITCH` | `pitch` | 行距不是 16 的倍数、超过 32768 字节或小于宽 × 每像素字节 |
| 4 | `RGA3_REJ_ADDRESS` | `address` | 地址为 0、不是 16 字节对齐或不小于 `0xFFE00000` |
| 5 | `RGA3_REJ_RECT` | `rect` | 矩形为空或越出所在表面 |
| 6 | `RGA3_REJ_SIZE` | `size` | 宽高超出硬件范围 |
| 7 | `RGA3_REJ_PARITY` | `parity` | 4:2:0 的矩形不是偶数，或 4:2:2 的起点与宽不是偶数 |
| 8 | `RGA3_REJ_ALIGN` | `align` | 输出矩形起点的字节偏移不是 16 的倍数 |
| 9 | `RGA3_REJ_ALPHA` | `alpha` | alpha 的取值或组合不可用 |
| 10 | `RGA3_REJ_ROTATION` | `rotation` | 4:2:2 的源要旋转 |
| 11 | `RGA3_REJ_SCALE` | `scale` | 缩小或放大超过 8 倍 |
| 12 | `RGA3_REJ_CSC_MODE` | `csc-mode` | 需要的色彩转换没有对应的硬件模式 |
| 13 | `RGA3_REJ_RGB_RANGE` | `rgb-range` | 需要 RGB 有限范围，硬件没有 |
| 14 | `RGA3_REJ_CSC_SAME_DOMAIN` | `csc-same-domain` | 同一域的两侧色彩空间不同 |
| 15 | `RGA3_REJ_TABLE` | `table` | 生成的写表没有通过本地的整表核对 |

## 4. 拒绝的字段名

字段名按表面所在的位置取：`out` 是输出表面，`layer0` 与 `layer1` 是两层。每处四项。

| 位置 | 格式 | 行距 | 亮度地址 | 色度地址 |
|---|---|---|---|---|
| 输出 | `out.format` | `out.pitch` | `out.y` | `out.c` |
| 第 0 层 | `layer0.format` | `layer0.pitch` | `layer0.y` | `layer0.c` |
| 第 1 层 | `layer1.format` | `layer1.pitch` | `layer1.y` | `layer1.c` |

整表核对不通过时，字段名取自内核共享头的核对结果：命令段缺某个寄存器是 `entry.cmd_regs`，`0x1BC` 非 0 是 `entry.reserved_1bc`；其余原因用 `entry.reg`。

表面之外的字段名：

| 项 | 字段名 |
|---|---|
| 层数 | `job.layer_count` |
| 输出矩形 | `out.rect` |
| 输出矩形的起点对齐 | `out.rect.x` |
| 输出 alpha | `job.out_alpha` |
| 一层的色彩空间 | `layer0.cs`、`layer1.cs` |
| 一层的 alpha | `layer0.alpha`、`layer1.alpha` |
| 一层的裁剪框与目标矩形 | `layer0.crop`、`layer0.dst`；第 1 层同 |
| 一层的朝向 | `layer0.rotation`、`layer1.rotation` |

## 5. 窗口的朝向

三个位写进读控制的 16、17、18 位：`ROT` 是顺时针 90 度，`XMIRROR` 与 `YMIRROR` 是在旋转之后按输出方向的两个翻转。`rotation` 是顺时针 90 度步数 0～3，`hflip`、`vflip` 是旋转之后在输出方向的两个翻转。

| `rotation` | `hflip` | `vflip` | `ROT` | `XMIRROR` | `YMIRROR` |
|---|---|---|---|---|---|
| 0 | 0 | 0 | 0 | 0 | 0 |
| 0 | 0 | 1 | 0 | 0 | 1 |
| 0 | 1 | 0 | 0 | 1 | 0 |
| 0 | 1 | 1 | 0 | 1 | 1 |
| 1 | 0 | 0 | 1 | 0 | 0 |
| 1 | 0 | 1 | 1 | 0 | 1 |
| 1 | 1 | 0 | 1 | 1 | 0 |
| 1 | 1 | 1 | 1 | 1 | 1 |
| 2 | 0 | 0 | 0 | 1 | 1 |
| 2 | 0 | 1 | 0 | 1 | 0 |
| 2 | 1 | 0 | 0 | 0 | 1 |
| 2 | 1 | 1 | 0 | 0 | 0 |
| 3 | 0 | 0 | 1 | 1 | 1 |
| 3 | 0 | 1 | 1 | 1 | 0 |
| 3 | 1 | 0 | 1 | 0 | 1 |
| 3 | 1 | 1 | 1 | 0 | 0 |

- 换算式：`ROT = rotation & 1`、`XMIRROR = hflip ^ (rotation >= 2)`、`YMIRROR = vflip ^ (rotation >= 2)`。
- 4:2:2 的源不能旋转 90 度或 270 度，只能镜像；180 度由两个镜像位表达，不受此限。

## 6. 窗口的缩放

每个轴各有直通与放大两个模式位，写进读控制的 20～23 位。

| 位 | 含义 |
|---|---|
| 20 | 水平直通 |
| 21 | 水平放大 |
| 22 | 垂直直通 |
| 23 | 垂直放大 |

| 一个轴的状态 | 系数 | 直通位、放大位 |
|---|---|---|
| 相等 | 0 | 1、0 |
| 缩小 | `65536 × (d - 1) / (s - 1) + 1` | 0、0 |
| 放大 | `65536 × (s - 1) / (d - 1)`，整除时再减 1 | 0、1 |

- 系数是 16 位小数，`SCL_FAC` 的低 16 位是水平系数、高 16 位是垂直系数。
- `s` 是旋转之后的源长度：旋转 90 度或 270 度时水平轴对源的高、垂直轴对源的宽。
- 倍数界：`(s >> 3) > d` 或 `(d >> 3) > s` 时拒绝，即缩小与放大都不超过 8 倍。

## 7. 写表的头

| 字段 | 取值 |
|---|---|
| `Magic` | `RKG_VID_SUB_PRIV_MAGIC`（`'WKGR'`） |
| `Version` | `RKG_VID_SUB_PRIV_VERSION`（1） |
| `Unit` | `RKG_VID_SUB_UNIT_RGA3`（7） |
| `Format` | `RKG_VID_SUB_FMT_RGA3`（`0x500`） |
| `Count` | 48 |
| `Flags` | 0 |

条目的偏移从 `0x100` 到 `0x1BC` 升序，每条一个寄存器。九个地址寄存器是 `0x110`、`0x114`、`0x118`、`0x150`、`0x154`、`0x158`、`0x1B0`、`0x1B4`、`0x1B8`；值非 0 时置 `RKG_VID_REG_F_IOVA`（1），值 0 时置 0。

## 8. 色彩转换的判定

一个窗口的判定用四个入参：窗口格式、窗口的色彩空间、输出格式、输出的色彩空间。前两个由这一层的 `src.format` 与 `cs` 给出，后两个由作业的 `out.format` 与 `out_cs` 给出。三个出参写进窗口读控制的 24、25、27:26 位。

| 模式 | 色彩空间 |
|---|---|
| 0 | BT.601 有限 |
| 1 | BT.709 有限 |
| 2 | BT.601 全幅 |
| 3 | BT.2020 有限 |

| 窗口格式 | 窗口色彩空间 | 输出格式 | 输出色彩空间 | Y2R | R2Y | 模式 |
|---|---|---|---|---|---|---|
| NV12 | `RGA3_CS_601_LIMITED` | B8G8R8A8 | `RGA3_CS_RGB_FULL` | 1 | 0 | 0 |
| NV12 | `RGA3_CS_601_FULL` | B8G8R8A8 | `RGA3_CS_RGB_FULL` | 1 | 0 | 2 |
| NV12 | `RGA3_CS_709_LIMITED` | B8G8R8A8 | `RGA3_CS_RGB_FULL` | 1 | 0 | 1 |
| NV12 | `RGA3_CS_2020_LIMITED` | B8G8R8A8 | `RGA3_CS_RGB_FULL` | 1 | 0 | 3 |
| NV12 | `RGA3_CS_709_FULL` | B8G8R8A8 | `RGA3_CS_RGB_FULL` | — | — | `csc-mode` |
| NV12 | `RGA3_CS_601_LIMITED` | B8G8R8A8 | `RGA3_CS_RGB_LIMITED` | — | — | `rgb-range` |
| B8G8R8A8 | `RGA3_CS_RGB_FULL` | NV12 | `RGA3_CS_709_LIMITED` | 0 | 1 | 1 |
| B8G8R8A8 | `RGA3_CS_RGB_FULL` | NV12 | `RGA3_CS_601_FULL` | 0 | 1 | 2 |
| B8G8R8A8 | `RGA3_CS_RGB_LIMITED` | NV12 | `RGA3_CS_709_LIMITED` | — | — | `rgb-range` |
| NV12 | `RGA3_CS_709_LIMITED` | NV12 | `RGA3_CS_709_LIMITED` | 0 | 0 | 0 |
| NV12 | `RGA3_CS_601_LIMITED` | NV12 | `RGA3_CS_709_LIMITED` | — | — | `csc-same-domain` |
| B8G8R8A8 | `RGA3_CS_RGB_FULL` | R8G8B8A8 | `RGA3_CS_RGB_FULL` | 0 | 0 | 0 |

- 拒绝的三行的"模式"一格写原因码。"—"表示不写这两个使能位：拒绝时三个出参都为 0。
- 拒绝的字段名是 `layer0.cs` 或 `layer1.cs`，取值是这一层的色彩空间。

## 9. 叠加段的取值

8 个寄存器从 `0x180` 到 `0x19C`，按偏移升序。三个情形的取值：

| 寄存器 | 单层、不透明 | 单层、取输入的 alpha | 两层、源覆盖 |
|---|---|---|---|
| `OVLP_CTRL` | 输出的域位 | 输出的域位 | 输出的域位与顶层 alpha 使能 |
| `OVLP_OFF` | 0 | 0 | 第 1 层 `dst` 的 x 与 y |
| 色键下限、上限 | 0 | 0 | 0 |
| 顶层控制 | 0 | 0 | 不预乘、因子 1、混合方式、全局 alpha |
| 底层控制 | `0x00FF0000` | 0 | `0x00FF0061` |
| 顶层 alpha | 0 | 0 | 混合方式、因子 1 |
| 底层 alpha | 0 | `0x14` | `0x60` |

- 输出的域位是 2 位（`OVLP_CTRL` 的 bit0 是 ABB、bit2 是域、bit4 是顶层 alpha 使能）：输出为 YUV 时域位为 1，顶层 alpha 使能只在两层时置 1。本库不置 ABB：两层总是写到输出表面（ABC）。
- 颜色控制的位：0 位预乘（0 预乘、1 不预乘）、1 位 alpha 取反（0 取逐像素、1 取 255 减逐像素）、3:2 位混合方式、4 位 alpha 计算（0 饱和、1 不饱和）、7:5 位因子、23:16 位全局 alpha。alpha 控制没有 0 位的预乘与 23:16 位的全局 alpha，其余同位。
- 混合方式的取值：0 全局 alpha、1 逐像素 alpha、2 逐像素乘全局。因子的取值：0 零、1 一（即 256）、2 对方 alpha、3 1 减对方 alpha、4 自身 alpha。
- `OVLP_OFF` 的 12:0 位是顶层的目标起点 x、28:16 位是 y。
- 两个色键寄存器写 0：请求模型里没有色键。
- 两个例子：顶层带逐像素 alpha、全局 128 时顶层控制是 `0x00800029`、顶层 alpha 是 `0x28`（混合方式"逐像素乘全局"）；顶层格式不带 alpha（`B8G8R8X8`）、全局 255 时是 `0x00FF0021` 与 `0x20`（混合方式"全局"）。底层控制与底层 alpha 在两层时都是 `0x00FF0061` 与 `0x60`，与顶层无关。

## 10. 写出段的取值

7 个寄存器从 `0x1A0` 到 `0x1B8`，按偏移升序。`out_rect` 是输出矩形，`pitch` 是输出表面的行距。

| 寄存器 | 取值 |
|---|---|
| `WR_CTRL` | 写模式 0、FBCE 稀疏位 1、像素格式、存放方式、10 位紧凑位 1、像素交换、`OUTSTANDING_MAX` 为 `0xF`（13 位起 6 位）、YC 交换 |
| `WR_FBCE_CTRL` | 0 |
| `WR_VIR_STRIDE` | `pitch >> 2` |
| `WR_PL_VIR_STRIDE` | `align(pitch / 每像素字节数, 16) >> 2` |
| `WR_Y_BASE` | `y_addr + out_rect.y × pitch + out_rect.x × 每像素字节数` |
| `WR_U_BASE` | NV12 时 `c_addr + (out_rect.y / 2) × pitch + out_rect.x`；其余格式 0 |
| `WR_V_BASE` | 0 |

- 像素格式、存放方式、像素交换、YC 交换取格式表的写侧四项（第 1 节）；`R8G8B8A8` 是像素格式 6 加像素交换 1。
- 写出段没有偏移寄存器。三个基址都按输出矩形的起点平移，色度基址的行折半。
- `WR_VIR_STRIDE` 占 14:0 位，`WR_PL_VIR_STRIDE` 占 16:0 位，两者单位都是字。
- FBCE 稀疏位、10 位紧凑位与 `OUTSTANDING_MAX` 在光栅写模式下不起作用或作用未知，取厂商驱动的值。

## 11. 核对次序

`rga3_check` 的次序，第一个不符即返回。字段名见第 4 节；拒绝时出参的表全为 0、条目数为 0。

| 步 | 内容 | 原因码 | 字段名 |
|---|---|---|---|
| 1 | 层数是 1 或 2 | `layers` | `job.layer_count` |
| 2 | 输出表面 | `format`、`pitch`、`address` | `out.format`、`out.pitch`、`out.y`、`out.c` |
| 3 | 输出矩形非空且不越出输出表面 | `rect` | `out.rect` |
| 4 | 输出矩形的尺寸 | `size` | `out.rect` |
| 5 | 输出为 4:2:0 时矩形的奇偶 | `parity` | `out.rect` |
| 6 | 输出矩形起点的字节偏移 16 对齐 | `align` | `out.rect.x` |
| 7 | 输出 alpha | `alpha` | `job.out_alpha` |
| 8 | 一层的表面 | 同第 2 步 | `layer0.format` 等；第 1 层同 |
| 9 | 裁剪框非空且不越出源表面 | `rect` | `layer0.crop` |
| 10 | 裁剪框的尺寸与起点加尺寸 | `size` | `layer0.crop` |
| 11 | 4:2:0 的奇偶；4:2:2 的起点与宽 | `parity` | `layer0.crop` |
| 12 | 4:2:2 的源旋转 90 度或 270 度 | `rotation` | `layer0.rotation` |
| 13 | 第 0 层的目标矩形等于输出矩形；第 1 层的目标矩形在输出矩形内 | `rect` | `layer0.dst`、`layer1.dst` |
| 14 | 目标矩形的尺寸 | `size` | `layer0.dst` |
| 15 | 输出为 4:2:0 时目标矩形的奇偶 | `parity` | `layer0.dst` |
| 16 | 每个轴的倍数不超过 8 | `scale` | `layer0.dst` |
| 17 | 色彩转换 | `csc-mode`、`rgb-range`、`csc-same-domain` | `layer0.cs` |
| 18 | 第 0 层的 alpha；第 1 层的全局 alpha | `alpha` | `layer0.alpha`、`layer1.alpha` |
| 19 | 48 条写表的本地整表核对 | `table` | `entry.cmd_regs`、`entry.reserved_1bc` 等 |

- 第 8 至 18 步按层各一遍，第 0 层走完再走第 1 层。
- 第 3、9、13 步的取值给"起点加尺寸"；第 6 步给 `x`；第 11、15 步给第一个奇数。

## 12. 分流判定的原因

`vcore_rga3_route` 的原因码与短词。短词由 `vcore_rga3_route_text` 给出，日志行 `video: rga3 route stream=<流号> reason=<短词> field=<字段> value=<取值>` 用它。库的原因另写一个码，短词是 `lib-<库的短词>`。

| 宏 | 短词 | 含义 | 字段名 | 取值 |
|---|---|---|---|---|
| `VCORE_RGA3_ROUTE_OK` | `ok` | 通过，出参带一份库的请求 | — | — |
| `VCORE_RGA3_ROUTE_SWITCH` | `switch` | 开关不允许 | `allowed` | 0 |
| `VCORE_RGA3_ROUTE_NO_NODE` | `no-node` | 节点映射没有 `"RGA3"` | `node` | 0 |
| `VCORE_RGA3_ROUTE_DISABLED` | `disabled` | 本设备的 RGA3 路径已停用 | `disabled` | 1 |
| `VCORE_RGA3_ROUTE_NO_LAYER` | `no-layer` | 没有层 | `layer_count` | 0 |
| `VCORE_RGA3_ROUTE_LAYERS` | `layers` | 层数大于 2 | `layer_count` | 层数 |
| `VCORE_RGA3_ROUTE_OUT_FORMAT` | `out-format` | 输出格式不在库的写侧格式里 | `output.format` | DXGI 的原值 |
| `VCORE_RGA3_ROUTE_OUT_SURFACE` | `out-surface` | 输出表面不可用 | `output.surface` | 1 没有分配、2 不是线性、3 没有 32 位地址 |
| `VCORE_RGA3_ROUTE_CS` | `cs` | 色彩空间换不成库的枚举 | `output.cs`、`layer.cs` | 换不成时为 `VCORE_RGA3_CS_NONE`（8） |
| `VCORE_RGA3_ROUTE_CLIP` | `clip` | 第 0 层的目标矩形超出输出目标矩形 | `layer.dst` | 边：1 左、2 上、4 右、8 下 |
| `VCORE_RGA3_ROUTE_BACKGROUND` | `background` | 第 0 层的目标矩形不等于输出目标矩形 | `layer.dst` | 边：1 左、2 上、4 右、8 下 |
| `VCORE_RGA3_ROUTE_DEINTERLACE` | `deinterlace` | 按场取行 | `layer.progressive` | 0 |
| `VCORE_RGA3_ROUTE_FILTER` | `filter` | 有滤镜要 GPU 做 | `layer.filters` | 1 亮度、2 对比度、4 色调、8 饱和度 |
| `VCORE_RGA3_ROUTE_TRANSFER` | `transfer` | 要换传输特性 | `layer.transfer` | 1 |
| `VCORE_RGA3_ROUTE_PRIMARIES` | `primaries` | 两侧有效原色不同 | `layer.primaries` | 1 |
| `VCORE_RGA3_ROUTE_IN_FORMAT` | `in-format` | 输入格式不在库的格式表里 | `layer.format` | DXGI 的原值 |
| `VCORE_RGA3_ROUTE_IN_SURFACE` | `in-surface` | 输入表面不可用 | `layer.surface` | 1 没有分配、2 不是线性、3 没有 32 位地址 |
| `VCORE_RGA3_ROUTE_BLEND` | `blend` | 第 0 层要混合 | `layer.alpha` | 平面 alpha 的 8 位值；逐像素 alpha 为 1 |
| `VCORE_RGA3_ROUTE_ALPHA_FILL` | `alpha-fill` | alpha 填充的组合库做不了 | `alpha_fill`、`alpha_stream` | 模式或流号 |
| `VCORE_RGA3_ROUTE_LIB` | `lib` | 库的核对不通过 | 库的出参 | 库的出参 |

- 流号是出问题的层所在的流（D3D 流数组的下标）；输出一侧的原因写 `0xFFFFFFFF`。
- `alpha-fill` 的字段名：模式本身做不了时是 `alpha_fill`（取值是模式），指定的流用不了时是 `alpha_stream`（取值是流号）。
- 原因码按上表次序排列，`VCORE_RGA3_ROUTE_REASON_COUNT` 是表尾，可直接用作计数数组的长度。

### 中立描述的各项

| 结构 | 字段 | 含义 |
|---|---|---|
| `vcore_rga3_surf` | `valid`、`linear` | 已分配且可映射；光栅（线性）排布 |
| | `y_addr`、`c_addr` | 两个平面的 32 位视频地址；单平面格式的 `c_addr` 为 0 |
| | `pitch`、`width`、`height` | 行距（字节）、这一层的像素宽高 |
| `vcore_rga3_route_layer` | `index`、`dxgi_format`、`has_alpha` | 流号、DXGI 格式、格式带 alpha |
| | `src[4]`、`dst[4]` | 左、上、右、下；源按旋转前的输入像素，目标按输出表面 |
| | `rotation`、`hflip`、`vflip` | 顺时针 90 度步数、旋转之后的水平与垂直翻转 |
| | `progressive` | 0 表示按场取行 |
| | `filters`、`transfer`、`primaries_differ` | 三项要 GPU 做的标志 |
| | `cs`、`plane_alpha`、`pixel_alpha` | 库的色彩空间、平面 alpha、逐像素 alpha 参与 |
| `vcore_rga3_route_in` | `allowed`、`node`、`disabled` | 开关、节点序（0 表示没有节点）、停用标志 |
| | `layer_count`、`layer[8]` | 层数与层 |
| | `out_dxgi_format`、`out_has_alpha`、`out_cs`、`out_surf` | 输出的格式、alpha、色彩空间与表面 |
| | `target[4]` | 输出目标矩形（已裁到输出表面内） |
| | `alpha_fill`、`alpha_stream`、`background_alpha_one` | alpha 填充的模式、流号，背景 alpha 是否为 1 |

### 状态到中立描述的换算

`VideoRga3Route.h` 的四个内联函数：

| 函数 | 换算 |
|---|---|
| `VcoreRga3CsOf` | `VlColorSpace` → `enum rga3_cs`：YUV 一侧按矩阵与范围（BT.601、BT.709、BT.2020 各有限与全幅两档），RGB 一侧按范围（全幅、有限）；换不成时回 `VCORE_RGA3_CS_NONE` |
| `VcoreRga3FilterFlags` | `StreamState` 的亮度、对比度、色调、饱和度四项：启用且取值不是该滤镜范围的缺省值 |
| `VcoreRga3TransferDiffers`、`VcoreRga3PrimariesDiffer` | 两侧都是 2.0 版（`tone`）且传输特性或有效原色（BT.601 与 BT.709 视为相同）不同 |
| `VcoreRga3AlphaOf` | `AlphaPlan` → 模式、流号与"背景 alpha 为 1" |

- 库不把 BT.709 全幅与 BT.2020 全幅当可用，换算照枚举给出，由库的核对拒绝（`lib-csc-mode`）。
- 11.1 版的保留标称范围 3、2.0 版的保留值与自定义值、表外的矩阵（BT.470BG）与未定的范围都换不成。


## 13. IEP2 的写表

IEP2 是去隔行单元（单元 8，格式 `0x600`），一次作业读三帧、写两个逐行输出。寄存器偏移与字段位的依据是厂商内核的寄存器头 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/rockchip_iep2_regs.h:15-172]，写序的依据是厂商的五个配置函数 [参考: ext-src/rockchip-kernel-6.1-mpp/drivers/video/rockchip/mpp/mpp_iep2.c:377-604]。

### 13.1 尺寸、缓冲与写表的头

| 项 | 取值 |
|---|---|
| 宽、高的上限 | 1920、1088 |
| 硬件的块 | 16 像素宽 × 4 行 |
| 运动检测（MD）缓冲 | 1920 × 1088 = 2088960 字节，既作源也作目标，跨帧保留 |
| 运动矢量（MV）缓冲 | 120 × 480 = 57600 字节，既作源也作目标，跨帧保留 |
| ROI 缓冲 | 120 × 272 = 32640 字节，每作业写一块全 0 |
| 写表的条目 | 60（单元 8 的全部可写偏移，每个一条） |
| 检测计数字 | 14（`0x400`～`0x434`） |
| 运动矢量直方 | 28 个字（`0x480`～`0x4EC`），56 个 16 位 bin |
| OSD 区 | 8 |

写表的头（`RKG_VID_SUB_ENC_PRIV.Table`）：

| 字段 | 取值 |
|---|---|
| `Magic` | `RKG_VID_SUB_PRIV_MAGIC`（`'WKGR'`） |
| `Version` | `RKG_VID_SUB_PRIV_VERSION`（1） |
| `Unit` | `RKG_VID_SUB_UNIT_IEP2`（8） |
| `Format` | `RKG_VID_SUB_FMT_IEP2`（`0x600`） |
| `Count` | 60 |
| `Flags` | 0 |

写表之后偏移 16400 是 8 字节的用户序号 `RKG_VID_SUB_ENC_PRIV.UserSeq`：0 表示不取结果，逐作业从 1 起分配。

### 13.2 写表的 60 条

表中的取值是 720 × 480（源行距 768、输出行距 720）与 1920 × 1080（两个行距都是 1920）两例；"地址"表示这一条置 `RKG_VID_REG_F_IOVA`。

| 序 | 偏移 | 名称 | 取值 |
|---|---|---|---|
| 1 | `0x004` | `IEP_CONFIG0` | `0x00010303`：输入与输出都是 420 半平面、UV 在前，bit16 调试数据使能 |
| 2 | `0x038` | `SRC_IMG_SIZE` | `0x01DF02CF`、`0x0437077F`：按 16 × 4 块对齐之后减 1，宽在低 11 位、高在 bit16 起 |
| 3 | `0x030` | `VIR_SRC_IMG_WIDTH` | `0x00C000C0`、`0x01E001E0`：源 Y 与 UV 的行距，单位是 32 位字 |
| 4 | `0x034` | `VIR_DST_IMG_WIDTH` | `0x000000B4`、`0x000001E0`：输出的行距，单位是 32 位字 |
| 5 | `0x040` | `DIL_CONFIG0` | `0x0002FF01`（顶场优先）、`0x0002FF21`（底场优先） |
| 6 | `0x060` | `SRC_ADDR_CURY` | 当前帧 Y，地址 |
| 7 | `0x06C` | `SRC_ADDR_CURUV` | 当前帧 UV，地址 |
| 8 | `0x070` | `SRC_ADDR_CURV` | 0，不标地址 |
| 9 | `0x064` | `SRC_ADDR_NXTY` | 下一帧 Y，地址 |
| 10 | `0x074` | `SRC_ADDR_NXTUV` | 下一帧 UV，地址 |
| 11 | `0x078` | `SRC_ADDR_NXTV` | 0，不标地址 |
| 12 | `0x068` | `SRC_ADDR_PREY` | 上一帧 Y，地址 |
| 13 | `0x07C` | `SRC_ADDR_PREUV` | 上一帧 UV，地址 |
| 14 | `0x080` | `SRC_ADDR_PREV` | 0，不标地址 |
| 15 | `0x084` | `SRC_ADDR_MD` | MD 缓冲，地址 |
| 16 | `0x088` | `SRC_ADDR_MV` | MV 缓冲，地址 |
| 17 | `0x0C0` | `DST_ADDR_MD` | MD 缓冲，地址（与第 15 条同一块） |
| 18 | `0x0C4` | `DST_ADDR_MV` | MV 缓冲，地址（与第 16 条同一块） |
| 19 | `0x08C` | `ROI_ADDR` | ROI 缓冲，地址 |
| 20 | `0x0B0` | `DST_ADDR_TOPY` | 顶场帧 Y，地址 |
| 21 | `0x0B8` | `DST_ADDR_TOPC` | 顶场帧 C，地址 |
| 22 | `0x0B4` | `DST_ADDR_BOTY` | 底场帧 Y，地址 |
| 23 | `0x0BC` | `DST_ADDR_BOTC` | 底场帧 C，地址 |
| 24 | `0x0E0` | `MD_CONFIG0` | `0x00000164`：θ = 1、r = 6、λ = 4 |
| 25 | `0x0E4` | `DECT_CONFIG0` | `0x3C3C001E`：残留门限 30、OSD 区数 0、两个梯度门限 60 |
| 26 | `0x0F0` | `OSD_LIMIT_CONFIG` | 0：位置限制关、位置数 0 |
| 27 | `0x0F4` | `OSD_LIMIT_AREA(0)` | 0 |
| 28 | `0x0F8` | `OSD_LIMIT_AREA(1)` | 0 |
| 29 | `0x0FC` | `OSD_CONFIG0` | `0x00020092`、`0x00020186`：像素门限 `(宽 × 26) >> 7`、行数 2 |
| 30 | `0x120` | `ME_CONFIG0` | `0x001444A5`：惩罚 5、奖励 10、相似门限 4、相似数 4、门限偏移 20 |
| 31 | `0x124` | `ME_LIMIT_CONFIG` | `0x00001B24`：左界 28 的 6 位补码 `0x24`、右界 27 |
| 32 | `0x130` | `EEDI_CONFIG0` | `0x0000000C`：门限 12 |
| 33 | `0x134` | `BLE_CONFIG0` | `0x00000001`：回退量 1 |
| 34～41 | `0x100`～`0x11C` | `OSD_AREA_CONF(0～7)` | 0（区数为 0，八个区都写 0） |
| 42～57 | `0x140`～`0x17C` | `DIL_MTN_TAB(0～15)` | 缺省运动表的 16 个字（见第 14 节） |
| 58 | `0x128` | `MV_TRU_LIST(0)` | 真运动矢量表第 0～3 项 |
| 59 | `0x12C` | `MV_TRU_LIST(1)` | 第 4～7 项 |
| 60 | `0x138` | `COMB_CONFIG0` | `0x001004FF`：八路 OSD 全有效、门限 4、16、0 |

- 偏移集合等于内核共享头 `driver/video_wtab.h` 的单元 8 可写表，共 10 段：`0x004`；`0x030`～`0x038`；`0x040`；`0x060`～`0x08C`；`0x0B0`～`0x0C4`；`0x0E0`～`0x0E4`；`0x0F0`～`0x0FC`；`0x100`～`0x11C`；`0x120`～`0x138`；`0x140`～`0x17C`。
- 18 个地址寄存器里 15 条置了 `RKG_VID_REG_F_IOVA`；三个 V 地址写 0 且不标地址。
- 真运动矢量表的项 k（k = 0～3）的 6 位值在 `[8k+7:8k+2]`、有效位在 bit `8k`；无效项整项为 0。

### 13.3 内核自管的偏移

这些偏移不在写表里，由内核读写；用户写表里出现它们会被作业校验拒绝。

| 偏移 | 名称 | 内核怎样用 |
|---|---|---|
| `0x000` | `FRM_START` | 每个作业最后写 1，启动硬件 |
| `0x008` | `WORK_MODE` | 每个作业写 1（IEP2 模式）；中断处理先读它核对模式 |
| `0x014` | `STATUS` | 复位时读 bit0（软复位完成） |
| `0x020` | `INT_EN` | 每个作业写 `0x33`（帧完成、OSD 区超限、总线错、超时） |
| `0x024` | `INT_CLR` | 中断处理写全 1 清 |
| `0x028` | `INT_STS` | 中断处理读；作业结果里的中断状态就是它的原值 |
| `0x02C` | `INT_RAW_STS` | 中断处理读 |
| `0x050` | `TIMEOUT_CFG` | 每个作业写 `0x83FFFFFF`（打开硬件超时） |
| `0x054` | `VERSION` | 只读；开发板实测 `0x20075708` |

### 13.4 作业之后读回的寄存器

| 偏移 | 内容 |
|---|---|
| `0x400`～`0x434` | 14 个检测计数，依次是 PD 的顶与底、当前帧场序的顶与底、下一帧的顶与底、边界消除的顶与底、帧合并非零与合并标志、OSD 区数、合并计数、梯度的顶与底 |
| `0x440 + 8i`、`0x444 + 8i`（i = 0～7） | OSD 区 i 的 x 与 y，各为起止两位 |
| `0x480`～`0x4EC` | 28 个运动矢量直方字：bin 2i 在低 16 位、bin 2i+1 在高 16 位；下标 0～55 对应运动矢量 −28～+27 |

- 读回只在作业完成之后有效；中断状态没有 bit0（帧完成）、或有 bit4（总线错）、bit5（超时）时，三个数组都不用。
- 直方图的零运动下标是 28；算真运动矢量表时先把它所在的 bin 清 0。

## 14. IEP2 的缺省参数

取值来自 MPP `iep2_init` 的初值，再按 `iep2_set_param` 换算 [参考: ext-src/rockchip-mpp/mpp/vproc/iep2/iep2.c:99-163] [参考: ext-src/rockchip-mpp/mpp/vproc/iep2/iep2.c:296-341]。

| 参数 | 取值 | 写进 |
|---|---|---|
| 输入格式、分量次序 | 3（420）、0（半平面 UV 在前） | `0x004` 的 `[1:0]`、`[5:4]` |
| 输出格式、分量次序 | 3、0 | `0x004` 的 `[9:8]`、`[13:12]` |
| 调试数据使能 | 1 | `0x004` 的 bit16 |
| 源 Y 行距、UV 行距 | 源行距除以 4，半平面时两者相同 | `0x030` 的 `[15:0]`、`[31:16]` |
| 输出行距 | 输出行距除以 4 | `0x034` 的 `[15:0]` |
| 输出模式 | 0（逐行） | `0x040` 的 bit4 |
| 场序 | 0 或 1，由调用方的帧格式给 | `0x040` 的 bit5 |
| 运动检测 λ、r、θ | 4、6、1 | `0x0E0` |
| 残留门限、OSD 区数、两个梯度门限 | 30、0、60、60 | `0x0E4` |
| OSD 位置限制与位置数 | 关、0 | `0x0F0` |
| 两个限制区 | 0、0 | `0x0F4`、`0x0F8` |
| OSD 像素门限、行数 | `(宽 × 26) >> 7`、2 | `0x0FC` |
| 运动估计的惩罚、奖励、相似门限、相似数、门限偏移 | 5、10、4、4、20 | `0x120` |
| 运动矢量左界、右界 | 28、27（左界写补码） | `0x124` |
| 边缘插值门限 | 12 | `0x130` |
| 边界消除的回退量 | 1 | `0x134` |
| 八路 OSD 有效、帧合并的三个门限 | 全 1、4、16、0 | `0x138` |
| 运动表 | 16 个字：`0x00000000`（4 个）、`0x01010000`、`0x06050302`、`0x0F0D0A08`、`0x1C191512`、`0x2B282420`、`0x3634312E`、`0x3D3C3A38`、`0x40403F3E`、`0x40404040`（4 个） | `0x140`～`0x17C` |
| 真运动矢量表 | 8 项都无效（两个字都是 0）；由上一作业的反馈改写 | `0x128`、`0x12C` |

- `0x040` 在 I5O2 每作业置 bit9～15 与 bit17，λ 小于 8 时另置 bit8。位 13、14 在手册里标为保留，按厂商写。
- 场序寄存器只取调用方给的帧格式，不做场序自动检测：本库不做反电视电影检测与只检测模式，OSD 区与 ROI 分析也不使用。

## 15. IEP2 执行层的日志行与计数

执行层（`VideoCoreDeint.h`）的日志行都以 `video: deint ` 开头。退回 bob 的行每个原因在每个设备上只写第一次，此后只计数：

```
video: deint fallback stream=<流号> reason=<原因短词> <字段>=<取值> …
```

| 原因短词 | 发生处 | 行里带的字段与取值 |
|---|---|---|
| `iep2-context` | 单元 8 的上下文、句柄或命令缓冲没有建起来 | `field=iep2-context value=0 ctx=<指针> hcontext=<值> cmd=<值>` |
| `input-va` | 一帧输入没有 32 位地址或不是线性 | `field=input-va frame=<cur/past/future> value=<valid> linear=<0/1> va=<地址>` |
| `input-size` | 三帧的尺寸或行距与当前帧不同 | `field=input-size frame=<…> value=<宽>x<高> stride=<行距> cur=<宽>x<高> stride=<行距>` |
| `input-align` | 一帧的对齐高度小于按 4 行对齐之后的高度 | `field=input-align frame=<…> value=<对齐高度> need=<要求> height=<逻辑高>` |
| `alloc` | 四块分配之一没建起来 | `field=alloc block=<md/mv/roi/output> value=<返回值> bytes=<字节数>`；三块之一清零时映射失败为 `field=alloc block=<md/mv/roi> value=map-failed bytes=<字节数>` |
| `import` | 两帧输出的某个平面别名导入失败 | `field=import frame=<0/1> plane=<0/1> value=NULL w=<宽> h=<高> offset=<偏移> stride=<行距> alloc=<句柄>` |
| `channels` | 一帧的分量视图无法创建 | `field=channels frame=<0/1> value=<第几张>` |
| `build` | 写表核对不通过 | `field=build value=<短词> <状态码> w=<宽> h=<高> src-stride=<源行距> dst-stride=<输出行距>` |
| `3D->iep2` | 3D → IEP2 的等待没有成立，或两帧输出上另一个视频上下文（RGA3）的作业等不到，这一次不提交 | `field=3D->iep2 value=<说明>`；后一种为 `field=video->iep2 value=<栅栏值> ret=<返回值>` |
| `submit` | 提交失败但不是设备丢失 | `field=submit value=<返回值> NTSTATUS=0x<…> user-seq=<序号>`；SubmitCommand 之前的拒绝只写返回值 |
| `iep2->3D` | IEP2 → 3D 的等待与 CPU 等都没有成立 | `field=iep2->3D value=<栅栏值> ret=<返回值> fence=<栅栏值>` |

- `build` 行的短词取写表库的状态短词（`ok`、`cap`、`size`、`field`、`stride`、`addr`），状态码是同一个枚举的数值。
- 设备丢失（栅栏读到饱和值、提交回设备已移除 `0xC00002B6` 或设备异常 `0xC01E0200`、等待回 `-ENODEV`）不写退回行，经入口的上报口报一次并回设备丢失。

拆设备时写一次合计行：

```
video: deint totals runs=<作业数> reuse=<复用次数> bob=<退回次数> lost=<丢失次数> user-seq=<下一个用户序号> <原因短词>=<次数> …
```

| 计数 | 含义 |
|---|---|
| `runs` | 提交成功的作业数（复用不在这里） |
| `reuse` | 复用上一次作业输出的次数 |
| `bob` | 退回 bob 的次数（与下面各原因项之和相同） |
| `lost` | 设备丢失的次数 |
| `user-seq` | 下一个作业的用户序号（已分配的个数加一） |
| 各原因项 | 该原因出现的次数，只列非 0 的 |

- 用户序号每个设备一份，逐作业递增，两路输入不重号：结果读回按（IEP2 上下文，用户序号）取项。
- 会话的三个缓冲与两帧输出的字节数见第 13.1 节；缓冲的两帧输出按 NV12 布局排，层距等于一帧的层大小。

## 16. 内核一侧的 IEP2 日志行

内核日志里与 IEP2 作业失败有关的行（`<原因>`、`<N>` 等是取值）。RGA3 两核的复位行首是 `video: rga<n> engine reset`，原因名与 IEP2 相同：

| 时机 | 级别 | 行文 |
|---|---|---|
| 上电链末步打开一组 IOMMU 的页错误与总线错中断 | `D` | `iep2-irq-mask-on iep2 0x81c <= 0x00000003`（逐笔写行）；读回不符时另有失败行，之后 `video: iep2 power-on chain failed at stage 11 (…)` |
| 上电链回退时把屏蔽写回 0 | `D` | `iep2-irq-mask-off iep2 0x81c <= 0x00000000` |
| 复位开始，上报页错误 | `W` | `video: iep2 engine reset (<原因>): <N> step(s), the page fault is reported after the completions; before: iommu status … raw … mask … fault addr …` |
| 复位开始，不上报页错误、`INT_RAWSTAT` 没有故障位 | `W` | `video: iep2 engine reset (<原因>): <N> step(s), no page fault to report; before: …` |
| 复位开始，不上报页错误、`INT_RAWSTAT` 有故障位 | `W` | `video: iep2 engine reset (<原因>): <N> step(s), the iommu raw status has fault bits 0x<位> that no interrupt reported (masked, not counted); before: …` |
| 清队列 | `W` | `engine reset (<原因>): <N> job(s) dropped from the queue …` |

- `<原因>` 是 `timeout`、`page fault`、`system request`、`adapter reset`、`slow reset`、`unit error`、`process destroy` 之一；`unit error` 是作业的中断状态（IEP2 的 `INT_STS`，RGA3 各核的中断状态）报错误位或硬件超时位（或作业后补的软复位失败），与解码单元的 `decoder error` 是同一档原因。
- `before:` 之后的读数是"组 0/组 1"两份；IEP2 只有一组，第二份是 `0xffffffff`（未读到）。`<位>` 只取 `INT_RAWSTAT` 的 bit0（页错误）与 bit1（总线错），不计入 `IepFault`。
