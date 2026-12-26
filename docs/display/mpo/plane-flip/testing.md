# 多平面翻页的测试

本文件列多平面翻页的主机单测与开发板判据。

## 主机单测

在仓库根目录运行：

```pwsh
pwsh -NoProfile -File test\run-disp.ps1
```

结果须为 `SELFTEST-DISP: PASS`。本模块相关的组都在 `hosttest_disp`，叠加窗口的写表在 `hosttest_mpo`：

| 组 | 覆盖 |
|---|---|
| `DSP-MPO-FLIP mpo` | 第 1 版的平面参数：源、平面数、图层号、开着 |
| `DSP-MPO-FLIP mpo3` | 第 3 版的平面参数：平面表与上下文的空指针、开着位、判序 |
| `DSP-MPO-FLIP mpo source 1` | 两台扩展时源 1 的每帧翻页，输入取蓝屏转储与冷开机两次的板上原值 |
| `DSP-MPO-VSYNC mpo flip done` | 探查档的呈现 flags `0x100c` 与 `0xc` 同为翻页类；转储那一帧（图层 0、编号 10、地址 `0xd7409000`）按编号报完成；按驱动顺序走一遍"模式切换 → 第 3 版翻页交来 → ISR 确认" |
| `DSP-MPO-FLIP win`（`hosttest_mpo`） | 叠加窗口的写表：1:1、2 倍放大、4 倍缩小、奇宽降采样、左上负坐标、右下越界各一组，12 笔的偏移、掩码与值逐笔核对（第 12 笔 `AXI_CTRL` 总线号；第 2 笔 `SCL_CTRL` 的掩码是 `0x0000FFFF`、第 4 笔 `REGION0_CTRL` 是 `0x00014F3E`）；关窗口两笔（`REGION0_CTRL` 清 `WIN_EN` 与 UV 交换、`CTRL0` 清 `Y2R`）；混合器两种四值；格式 21、22、32 与 RB 交换（`REGION0_CTRL` bit14）；YMIRROR；垂直翻转不裁剪、上边裁 50 行、下边裁 50 行三组的首行与地址，不翻转上边裁剪一组；源矩形从 (100, 40) 起一组、再左裁 20 列一组；源矩形越出分配（右边、下边、分配宽 0）与行距装不下到源矩形右边的一行各一条；YCbCr 4:4:4 输出下 `CTRL0` 的 R2Y 与 CSC（BT709L、BT2020）、RGB 输出各一条；线性 CLUSTER3 源矩形从 (64, 32) 起的地址、桌面形式不写转换位、叠加形式写 R2Y 与 CSC、越出分配拒；12 条拒绝；窗口名 `RkgDispCalcMpoWinLabel`：开发板实测的窗口 7 取名 `CLUSTER3`，与按结果码取名的 `RkgDispCalcMpoWinName(7)` 不同，其余池用窗口逐个核对 |
| `DSP-MPO-FLIP flip`（`hosttest_mpo`） | 多平面一笔提交的写清单：两平面缺省布局 17 笔逐笔核对（第 0 笔是桌面地址、第 1～12 笔 Esmart 叠加、第 13～16 笔混合器），两个口各一组；CLUSTER2 桌面三平面布局 34 笔（层 1 CLUSTER3 用 Cluster 的 13 笔：`CTRL2` 的读通道号 6/7、`AFBCD_CTRL` 的行缓冲半块位、`CLUSTER_CTRL` 的使能加总线位、使能笔放最后；层 2 ESMART2 用 Esmart 的 12 笔；桌面那一笔的偏移按类别取 `+0x10`）；Cluster 平面带翻转拒（字段 `Flags`）、电源位不过拒（字段取电源子结论）、层 2 提了而池仅两平面拒；不透明与预乘 Alpha 两种混合器；混合值不是 0 或 1 时一条；没有叠加层要写或要关时写清单为空、桌面那一笔与单平面翻页相同；仅换叠加平面（平面数 1、层 1、桌面地址 0）时 17 笔、第 0 笔留空；平面数超限、池没有叠加窗口、层号不是 1、窗口不是池里那个、混合器偏移不对各一条；叠加平面被拒时写清单为 0 笔，字段与取值逐条核对（源左为负、源上为负、宽高为 0、超过 4096、有效区为 0、格式、行距、地址、两个读通道号、倍率、奇宽、整块屏外、裁完太小） |
| `DSP-MPO-FLIP desk only`（`hosttest_mpo`） | 只提层 0 的翻页：层 0 状态的规则（开发板实测 `Blend 0x1` 由隐藏变预乘、`Blend 0` 由预乘变不透明、列着而关着变隐藏、没列沿用且出参可为空）；桌面混合器的写清单（5 笔、第 0 笔留空、`0x6A0`～`0x6AC` 四笔、三种混合的四组值、`OvPresent` 全 0、`Layer` 不是关窗口清单的 `RKG_DISP_MPO_LAYER_NONE`）；混合器偏移 0 与混合值 3 时回 0 且空清单；层 1 开着（叠加层 `0x1`）、上一次层 0 隐藏的那一帧在只提层 0 的翻页里改成预乘 Alpha（不停留在隐藏），没有开着的叠加层时混合值为 0、调用方不出清单 |
| `DSP-MPO-FLIP close`（`hosttest_mpo`） | 关平面与关窗：关窗口的写清单（第二个口的 ESMART1 关到 `0x1A10` 与 `0x1A00` 两笔、第一个口 `HwCursor` = 0 时 ESMART3 关到 `0x1E10` 与 `0x1E00`，第 1 笔掩码 `WIN_EN \| UV 交换`、第 2 笔只有 `Y2R`，格式位留在现值里，读回 `0x00000241` 变成 `0x00000240`，这个现值是设想的值 `[推断]`）；Cluster 窗口关窗是两笔（CLUSTER3 的 `WIN_CTRL0` `0x1600` 与 `CLUSTER_CTRL` `0x1700`，各清 bit0）；清单带窗口所属的口；已经关着、没有叠加窗口、窗口是池不认识的编号（CLUSTER0）、入参为空各一条，都一笔不排；清单没有平面（`Layer` = `RKG_DISP_MPO_LAYER_NONE`，两个叠加格与编号都是 0）；一帧放行的平面数 `Mpo` = 0/1/2/其它非 0 各一条（`Mpo` = 1 池两个平面放行两个、池一个或不可用时拒且仍放行一个、`Mpo` = 2 拒两个并返回 `probe mode`、`Mpo` = 0 拒两个、其它非 0 值按 1）；第 1 版的核对在平面数 0 与平面没开时都返回"没有开着的平面" |
| `DSP-MPO-FLIP refuse`（`hosttest_mpo`） | 多平面入口的拒绝之后仍然报完成。平面表按板上原值建（`RKG_DISP_MPO_REFUSE_TABLE`）：被拒那一笔 1 个平面、层 0、`InputFlags 0x5`、present id 1、段 0、地址 0；两平面那两笔 层 0 625/0xd8bc4000 与层 1 关门 20013、层 0 808/0xd7409000 与层 1 1334。核 `RkgDispCalcMpoRefusePlan` 记哪些层、哪个编号、开着的层 0 的段/地址/编号（只提叠加层、层 0 关着、层号越界、同层两次、空表各一条）；平面表读不读得出来（第 3 版空表、平面数超过 3、平面指针为空、源号越界含 `D3DDDI_ID_UNINITIALIZED`；平面数为 0 与第 1 版读得出来）；五支与多平面有关的拒绝（探测档、放行数、同层两次、层号越过放行数、窗口写表）逐支核返回值 0、层 0 编号 625 入已扫、`RkgDispCalcFlipRefuseApply` 清掉待确认项；两个图层（625 与 20013）在同一张类型 10 的通知里且 625 只占一项，同一份记录第二次计算出的通知项与编号不变；被拒那一笔的通知只带层 0 编号 1（地址 0、段 0）；写点拒绝、`Wrote` 为影子集时对着一张真的叠加窗口写表（笔数 > 0）核 `RkgDispCalcFlipBranch` 的结论；只换叠加层到没点亮的第二个口时层 0 不记、叠加层的编号照记、等点亮后报 |
| `DSP-MPO-FLIP desk off`（`hosttest_mpo`） | 层 0 列在表里而关着、层 1 开着的那一笔，输入是开发板实测的 `-dflip` 一笔（层 0 关、`present id 984`；层 1 在 CLUSTER3 开着、`present id 19970`、`pa 0xd95bd000`）：归位、写清单不访问 CLUSTER2 与 ESMART3、层 0 的编号与层 1 进同一笔（上一笔 983 取设想值）、生效前后两张通知、之后只提叠加层的一笔不去掉层 0、零写入的一笔下一个帧起点生效、拒绝路径同样记层 0 编号 |
| `DSP-MPO-FLIP reset`（`hosttest_mpo`） | 复位时关全部叠加窗口：开发板实测的 TrackMania 那一笔（层 0 关、层 1 是 CLUSTER3、`pa 0xd81cb000`）先走翻页写表落到模拟寄存器；超时恢复时 CLUSTER3 只在翻页记录里（`HwCursor` 1），清单三笔加第一个口的 `CFG_DONE`，不访问 CLUSTER2 与 ESMART2/3 的块；第二阶段使能位已是 0，一笔不写；随后只列层 0 的翻页只写 CLUSTER2 的 MST 与 `CFG_DONE`，桌面出来；两份记录同一窗口只关一次（Esmart 两笔加 `CFG_DONE` 三笔）；记录等于任一口的桌面窗口不关（`DeskSkip`）；已关的不写；两个口各发本口 `CFG_DONE`（Cluster 两笔 + Esmart 两笔 + 各口一笔）；空指针 |
| `DSP-MPO-FLIP raw kind`（`hosttest_mpo`） | 第 3 版调用的分类与原始参数行的限次。输入是开发板实测：接口 3.2 开机约每 2 秒一笔关平面（1 个平面、层 0 关、编号 0）判"系统关平面"；接口 3.0 的桌面呈现（层 0 开、编号 4999）判"呈现"；接口 3.0 的叠加翻页（层 0 关、717，层 1 开、1）判"呈现"，只看层 0 那一项判"关掉平面的呈现"；平面数 0 与空表判"系统关平面"；限次边界（第 6、7 次，关平面第 4、5 次）与按板上调用序列数出的行数 |
| `DSP-MPO-CHECK layers`（`hosttest_mpo`） | 核对与翻页共用的层号归位 `RkgDispCalcMpoLayerSet`：板上那次核对放行的两个平面原值（下文）过一遍核对、倒过来排再过一遍、同层两次拒（字段 `LayerIndex (used by two planes)`）；归位的几种排法——层 0 加层 1、仅提层 1、层 1 排在前、叠加层提了而关着、两个都关、放行数 1 时层 1 拒、放行数 0 按 1 算、同层两次、层 3 越界、关着的层 3 不算提到、平面数 0、空表、平面数 4、输出为空；板上那组叠加平面的写清单（CLUSTER3 的 13 笔加混合器四笔共 18 笔，MST `0xd87d1000`，什么都不关），仅换叠加平面时同一张写表、第 0 笔留空，叠加层提了而关着时仅记要关，同层既写又关拒；拒绝行与通过行的限频（48 次写 16 行、1024 次写 20 行，边界 16/17/255/256/257） |
| `DSP-MPO-AFBC flip afbc overlay`（`hosttest_mpo`） | 叠加平面按分配的布局选写表：第一个口 CLUSTER2 桌面、层 1 是 CLUSTER3 的 AFBC 平面（板上实测的 960×540、目标 `480,270,1440,810`、地址 `0xd87d1000`、读通道号 6/7），清单是桌面一笔加 AFBC 的 20 笔加混合器四笔共 25 笔，`act_info` 与 `afbcd_pic_size` 都是 `0x021B03BF`、`vir_width` 是 `0x003C03C0`、`dsp_st` 与 `afbcd_dsp_offset` 都是 `0x010E01E0`、`afbcd_ctrl` 是 `0xD4`、`cluster_ctrl` 是 `0x2003`；AFBC 落在 ESMART2 上拒（原因 `an AFBC plane cannot be scanned on an Esmart window`、字段 `the allocation layout`、取值 1）；源左、源上不为 0 各一条（块内偏移写进 `transform_offset`），缓冲宽高与源宽高不等一条（`vir_width` 的 `[31:16]` 按源宽、`[15:0]` 与 `win_vir` 按分配宽），带翻转一条（AFBC 的旋转与翻转位恒写 0），电源位不过一条；同一平面改线性仍是 13 笔；层 1 AFBC 加层 2 线性的三平面清单正好 41 笔；格式 31 的 AFBC 平面线性格式码 3、`afbcd_ctrl` `0xC8` |
| `DSP-MPO-CHECK path map`（`hosttest_mpo`） | 叠加层的 `ClipRect`、源模式到本口目标坐标映射、合计倍率与复制回退，共 22 条。开发板实测的全屏 1920×1080 → 3840×2160 与窗口 `1535×1004`、`93,0,1628,1004` 两组，除纯函数矩形外还过核对和 AFBC Cluster 写表，核 `DSP_ST`、`DSP_INFO`、`SCL_FACTOR`；同尺寸无裁剪不变、垂直翻转裁剪、空裁剪 `clip`、1 像素因子不下溢、合计 10 倍 `scale`、复制源含叠加层拒绝与仅桌面放行 |
| `DSP-MPO-YUV yuv flip`（`hosttest_mpo`） | 翻页按分派写窗口、让出窗口时同一笔关掉、YUV 平面的色度地址（见下文）。第一个口 CLUSTER2 桌面的池、`SYS_STATUS0` 取开发板实测的 `0x00001002` |
| `DSP-MPO-YUV yuv board`（`hosttest_mpo`） | 开发板实测的翻页序列：第二个口 ESMART0 的 NV12 960×540 1:1 写表与双缓冲同一次 `CFG_DONE` 原子切换亮度与色度地址、第一个口 ESMART2 的 NV12 960×540 放大至 1920×1080（`scale 0x7fee 0x7fe1`）、第一个口全部平面关闭一笔（`present id 973` 与 `922`）：桌面 CLUSTER2 扫描 `0xD5260000`（IOMMU 未就绪）或恒等窗口地址 `0xE5D10000` 时保持开启并仅关闭 ESMART2，扫描光圈地址 `0x41030000` 时关闭 CLUSTER2（`0x1400` 与 `0x1500` 清 bit0）并发 VP2 `CFG_DONE`、`DIRQL` 下不等；RGB 平面两口与第二个口 AFBC 拒绝不变 |
| `DSP-MPO-FLIP all planes off`（`hosttest_mpo`） | 全部平面关闭的分类与桌面窗口的处置（[全部平面关闭的规则](design.md#全部平面关闭的规则)）。开发板实测输入：第 3 版平面数 1、层 0 关、编号 0（系统关平面，`PASSIVE_LEVEL`）与编号 628（`DIRQL`），第二个口 CLUSTER1 扫描光圈地址 `0x41030000`：关叠加窗口与 CLUSTER1（`0x1200`、`0x1300`）并发 VP1 `CFG_DONE`，`PASSIVE_LEVEL` 等自清、`DIRQL` 不等且编号 628 随同一笔锁存；平面数 0 与第 1 版同样分类；未列出的叠加层仍开着时不算全关。同一笔改为恒等窗口地址 `0xE5D10000`、IOMMU 未就绪、桌面窗口没有开着、口没有就绪各一条：桌面窗口不写；视频端口待机时只写不等。光圈边界：`0x40000000` 与 `0x7FFFF000` 在内，`0x80000000`、`0x3FFFFFFF` 与没有页表规划时不在内。处置行的汇总类别与名称；平面全关之后第一笔翻页写整张 AFBC 表重开 |

`DSP-MPO-CHECK layers` 的输入是开发板实测：`DeskCluster` = 3、`Mpo` = 1、第一个口单屏时核对放行的两个平面——
平面 0 层 0、格式 21、源与目标都是 `0,0,1920,1080`、旋转 1、`StretchQuality` 2、`ColorSpaceType` 0、`SDRWhiteLevel` 0、
`Blend` 0x1；平面 1 层 1、格式 21、源 `0,0,960,540`、目标 `480,270,1440,810`、其余同平面 0 而 `Blend` 0x0。池是第一个口的
CLUSTER2 桌面加 CLUSTER3（混合器 `0x690`）与 ESMART2；叠加平面的段地址 `0xd87d1000`（`gpudiag` 的 `window pa`）、
行距 3840，桌面的扫描地址 `0xd7409000`。这一组之后第 3 版翻页被拒了 48 次（开发板实测），用例把系统可能的几种
排法逐一输入归位函数。

池的 `State` 由 `RkgDispCalcMpoPool` 按返回值填好，`DSP-MPO-POOL enable` 的两条池用例核对 `Pool.State` 与返回值一致。
`flip3` 拒绝行的 `state <N>: <原因>` 用的就是这个字段，取值与拒绝结论一致（`RkgDispCalcMpoPool`，`driver/dispout_mpo_calc.c`）。

`DSP-MPO-CHECK path map` 的两组开发板输入使用 AFBC 分配与 CLUSTER3：全屏例期望 `DSP_ST = 0`、`DSP_INFO = 0x086F0EFF`、
`SCL_FACTOR = 0x7FF07FF7`；窗口例期望 `DSP_ST = 0x000000BA`、`DSP_INFO = 0x07D70BFD`、
`SCL_FACTOR = 0x7FEF7FF5`。期望值由 `vop2_scale_factor` 同一算式计算。
另核 `ClipRect` 在路径映射之前裁剪、垂直翻转从源下边换算、空裁剪与合计倍率越界的原因名，以及复制源仅在没有叠加层时放行。

`DSP-MPO-YUV yuv flip` 的输入：第一个口的池与 `DSP-MPO-FLIP reset` 同一份（CLUSTER2 桌面、层 1 的 CLUSTER3、层 2 的 ESMART2，
`SYS_STATUS0` 是开发板实测的 `0x00001002`）；NV12 平面取 `yuv_expect.out` 的 A 组（1920×1080、行距 2048 的解码表面、
色度起点 `0x220000`、首地址 `0xDF409000`），窗口换成 ESMART2 之后读通道号是 `0x0C`/`0x0D`、总线 1、色度地址
`0xDF629000`。核四件事：

1. 单层 NV12 分到 ESMART2：清单 1 + 14 + 4 = 19 笔，其中 11 笔的偏移、掩码与值逐笔核对（`SCL_FACTOR_YRGB`、
   `SCL_FACTOR_CBCR`、`SCL_CTRL`、`CTRL1`、`REGION0_CTRL` 的格式笔、`VIR`、`MST_YRGB`、`MST_CBCR`、
   `REGION0_CTRL` 的 `WIN_EN` 笔、`CTRL0`、`AXI_CTRL`，含 `REGION0_CTRL` `0x00010008`、`VIR` `0x02000200`、
   `CTRL0` `0x5`），`ACT_INFO`、`DSP_INFO`、`DSP_ST` 三笔是同一组 1920×1080 的几何，由 `DSP-MPO-YUV yuv win` 的 A 组覆盖；
   桌面混合器在 `0x6A0`。
2. 层 1 从 CLUSTER3 的 RGB 换成 NV12：清单先有 CLUSTER3 的两笔关窗（`0x1600`、`0x1700`），再有 ESMART2 的 14 笔。
3. 再下一帧换回 CLUSTER3 的 RGB：先有 ESMART2 的两笔关窗（`0x1C10` 掩码 `0x00010001`、`0x1C00` 掩码 `0x00000001`），
   再有 CLUSTER3 的 13 笔加混合器与 Cluster 混合级，共 28 笔。
4. 层 1 没列出（留在 CLUSTER3）而这一帧只列层 2 的 NV12：CLUSTER3 的块一笔不写；分派对"层 1 开着在 ESMART2、只列
   层 2 的 RGB"回"层序不合"，原因原文 `layer 1 is not in this call and sits on ESMART2; the layer order needs it on
   CLUSTER3`；层 1 提了而关着、层 2 的 RGB 落在同一窗口时直接改写 12 笔、不先关；只关窗口的一笔（没有层落在叠加窗口上）
   是关窗两笔加桌面混合器四笔；同一个窗口既分给开着的一层又要关时拒（`the layer index is beyond what this port allows
   or used twice`）；NV12 解码表面的整块长度 `3334144`。

`DSP-MPO-FLIP flip` 的两平面与三平面两组里，`SCL_CTRL` 与 `REGION0_CTRL` 两笔的掩码按本模块加宽（值不变），回执逐条列出
改了哪几条断言。ESMART0 的复位读数里 `REGION0_CTRL`（`0x1810`）与 `SCL_CTRL`（`0x1830`）都是 0，加宽的位在现值里本来
就是 0，清掉之后与改动前逐位相同，见 `docs/display/mpo/yuv-planes/platform.md` 的寄存器读数。

`D65` 的输入与逐条用例见[多平面完成上报的测试](../plane-vsync/testing.md)。

`DSP-MPO-FLIP win` 的输入取板上的原值：几何是第二个口 1920×1080 的桌面（行距 7680），地址是第 3 版翻页那一次退役前扫描段块内、
`0xdf409000`，读通道号是 ESMART1 的 `CTRL1` 读数 `0x000010C0`，1:1 的 `SCL_CTRL` 是板上 EDK2 写的 `0x44`。
写出的 `CTRL1` 逐位等于板上读数，换成 ESMART3 那一对号（`0x0A`/`0x0B`）得 `0x0000B0A0`，也与开发板光标绑定后的
读数相同。

`DSP-MPO-FLIP flip` 用同一份板上读数：桌面地址 `0xdf409000`、层序与归属是状态 A、第二个口的叠加窗口是 ESMART1、
第一个口按 `HwCursor` = 0 的池是 ESMART3。叠加平面自己的段内地址没有单列在板上读数里，用例取退役前扫描段块内的一个页对齐值并标 `[推断]`。

`DSP-MPO-FLIP flip` 的三平面用例输入 CLUSTER2 桌面的布局（`DeskCluster` bit0 换窗成功之后的记录）与 `SYS_STATUS0` 的
板上读数 `0x00001002`（电源位全 0）；电源位变体 `0x00001802`（bit11 置起）是设想的值，标 `[推断]`。
`DSP-MPO-FLIP close` 也按同一份布局取窗口：ESMART1 的 `REGION0_CTRL` 在块内 `+0x10`（`0x1A10`），ESMART3 在 `0x1E10`，
CLUSTER3 的 `WIN_CTRL0` 在 `0x1600`、`CLUSTER_CTRL` 在 `0x1700`。
关窗口那一刻的 `REGION0_CTRL` 现值没有板上读数，用例取 `WIN_EN` = 1、格式码 0 的 `0x00000001` 并标
`[推断]`；另一组用 `0x00000241` 核"格式位留在现值里"，这个数同样是设想的值，也标 `[推断]`。掩码仅有 `WIN_EN` 这一点
与板上无关。清单的 `Port` 取自调用方：写点按它判本口，端口对不上一笔都不写，因此两个口各输入自己的口名
（`ESMART1` → 1、`ESMART3` → 0）并核对清单里带回来的口（`TestMpoClose`，`test/disp/mpo_flip.c`）。
第 3 版那一版的同名核对（`dispout_calc.c` 的 `RkgDispCalcMpoCheck3`）
在 `hosttest_mpo` 里声明不出来：`dispout_mpo.h` 用同一个名字放了核对 DDI 的纯函数。它的"没有开着的平面"由
`hosttest_disp` 的 `DSP-MPO-FLIP mpo3` 覆盖（`TestMpoWin`，`test/disp/mpo_win.c`）。

### 内核状态机测试

`test/kshim/test_kmd_disp.c` 与 `driver/` 下的源文件、内核垫片 kshim 一起编译成 x64 用户态程序，在电脑上运行第 3 版多平面翻页、帧开始上报与停止设备收尾的生产代码，缺省开 AddressSanitizer。VOP2 是一段虚拟寄存器窗口，帧开始由测试触发，适配器的搭法与参数见[翻页的测试](../../scanout/flip/testing.md)的同名一节。kshim 记录全部寄存器读写，在运行中核对 IRQL 与锁序；每个用例结束时核对池、页与映射 0 泄漏，线程回到 `PASSIVE_LEVEL` 且不持锁。

```
pwsh -NoProfile -File test/run-kshim.ps1 -Only test_kmd_disp
```

结果：程序一段末行 `RESULT: PASS`，脚本末行 `SELFTEST-KSHIM: PASS (<n> ok, 0 warnings)`。不带 `-Only` 时运行全部程序。

| 用例 | 条件 | 期望 |
|---|---|---|
| `disp-overlay-on-off` | 桌面先经第 1 版翻页上屏。之后按开发板上 `d3d11probe -dflip` 的次序调第 3 版设扫描地址，每笔两个平面（层 0 桌面，层 1 是 960×540、格式 21 的叠加层）：一笔层 0 关、层 1 开；一笔层 0 开、层 1 关；最后叠加层再开一次，然后停止设备。每一笔之后一次帧开始 | 叠加层开的一笔写 CLUSTER3 的扫描地址与窗口使能，并写 `CFG_DONE`；开着的层位图为 1，层 1 的窗口是 CLUSTER3；帧开始报一条 `CRTC_VSYNC_WITH_MULTIPLANE_OVERLAY2`，关着的层 0 与层 1 各报这一笔的编号。叠加层关的一笔清 CLUSTER3 的窗口使能，开着的层位图为 0；帧开始时关掉的层 1 也报这一笔的编号。叠加层开着时停止设备，显示一段写 CLUSTER3 的控制寄存器清掉窗口使能，日志有 `planes reset (stop)` |

- `disp-overlay-on-off` 防止的两处缺陷：一是关着的层不报这一笔的编号时，系统为这次翻页建的翻页项等不到完成，开发板上约 2 秒后按翻页队列超时进入超时恢复；二是停止设备时不关叠加窗口，CLUSTER3 留在打开状态。

## 开发板判据

在开发板上按下列步骤运行。

1. 设 `Mpo` = 0：回归 `run-stage2-t4b.ps1` 的结果与改动前的包相同。
2. 设 `Mpo` = 2 并重启 GPU 设备：
   - 10 分钟内没有 `E tdr: ResetFromTimeout`；
   - Linkr 截图是桌面，拖动窗口时画面在动；
   - 内核日志有 `disp.irq: source 0 target 0 plane flip done: layer 0 present id <N>`，编号逐行变化。
3. 第 2 步如果仍有超时恢复：第一次超时之后日志有 `disp.mpo: probe mode exit`，持久状态键里的 `Mpo` 已是 0
   （参数键里的 2 不动，读取时持久状态优先）；
   之后重启开机正常，不再蓝屏。这一条的细节见[能力与配置核对的测试](../caps-check/testing.md)。
4. 设 `Mpo` = 2 时运行一次回归脚本，按脚本中的多平面叠加步骤判读。
5. 设 `Mpo` = 1、`HwCursor` = 0，运行 `d3d11probe -mpo -display <第一个口> -seconds 6 -hold 20`。判：
   - 内核日志有通过行 `disp.mpo: flip3 source <N> pass #<n> (Mpo 1): <P> plane(s) in the call, port <P>, …`，其下
     `plane <i>: layer 1 enabled 1 … window <叠加窗口> … pa <探针缓冲的地址>`；
   - `flip3 … rejected` 行 0 条，或每一条都写出原因、字段与各平面；`gpudiag disp` 的 `mpo:` 行 `rejects` 等于
     `mpo v1 … v3` 那一行两个 `reject` 之和；
   - 探针运行中 `gpudiag disp` 的 `mpo port<P>` 行 `win_en 1`、`scanned pa` 是探针缓冲的地址；
   - 静止段的 Linkr 截图：深灰底，正中一个青绿方块，桌面其余部分与运行前一致；
   - 没有 `E tdr: ResetFromTimeout`；探针报 `mpo mode … overlay` 大于 0。
6. 第二个口同样运行一次（`-display <第二个口>`）：日志里的叠加窗口是 ESMART1，其余同第 5 步。
7. `DeskCluster` = 3、`Mpo` = 1、仅接第一个口（复制拓扑下单屏），重启 GPU 设备，运行 `d3d11probe -mpo -display 1 -seconds 6
   -hold 20`：判据同第 5 步，叠加窗口是 CLUSTER3。两个口都接时补运行 `flip3 … planes 2` 的那一条：`flip3` 拒绝 0，10 分钟
   没有超时恢复。回退：写 `Mpo` = 0、删 `DeskCluster`，重启 GPU 设备，两个口回到 ESMART2、ESMART0。
8. 被拒翻转的完成上报：设 `FlipRejectOnce` = 1，等 1 s（热插拔线程重读到新值，内核日志出 `disp: FlipRejectOnce 0 -> 1 …`）。判：
   - 启动日志有一行 `disp: FlipRejectOnce 1 (registry): …`；
   - 第一笔翻页之后有一条 `disp.mpo: flip3 … rejected #1 … status 0x00000000; …no register written, recorded as
     scanned, …`（本体在写点之前的拒绝；慢路径超时或写点拒绝时那一句换成本口地址已写/叠加笔进了影子寄存器；
     普通翻页是 `disp.flip: … flip rejected (…) … recorded as scanned …`），`gpudiag disp` 的 `reject` 为 1
     （本版本的 `reject` 也加），`flip` 计数之后继续增长；
   - 桌面在两个口都恢复，10 分钟内没有超时恢复，`pnputil /restart-device ACPI\RKCP3005\0` 能退出；
   - 同一份记录在后续每张垂直同步里重复报，内容不变；`gpudiag disp` 的 `mpo vsync` 行能看到层 0 的编号。
   再设一次重启设备重复第 2 条（`pnputil` 退出）；删开关重启设备回到基准（日志不再有这一行，`reject` 为 0）。
9. 缺省配置（不设 `Mpo` 与 `DeskCluster`，只接第一个口）运行 `d3d11probe -dflip`。判：
   - `RESULT pass=3 fail=0`，没有 `E tdr: ResetFromTimeout`；
   - 层 0 关、层 1 开的那一笔（集合变化行 `overlay layers 0x0 -> 0x1`，层 0 `enabled 0`）之后翻页继续，没有等待行。
10. 复位关窗（超时恢复一路，切片 `tdr-close` 与 `tdr-close-hwsch0`）：经 PnP 重启 GPU 设备时系统先送"全部平面关闭"再停设备，
    停止路径上已经没有打开的叠加窗口，`(stop)` 这一项走不到，因此改走超时恢复（`ResetFromTimeout` 的
    `(tdr reset)` 与 `RestartFromTimeout` 的 `(tdr restart)` 两个调用点）。整卡复位按
    [造整卡复位](../../../kmd/recovery/tdr/testing.md#造整卡复位)的做法造：开关 `EngineReset` = 0（设备启动时读，
    切片的开关组首由运行器重启一次 GPU 设备），复位核心对系统的单引擎复位回 `STATUS_UNSUCCESSFUL`，系统升级整卡复位；
    `d3d12probe -hang`（`RK_D3D12` = 1）在每个渲染适配器上各挂起一次，开发板上有两个，一次运行整卡复位两次。
    两种调度走到复位 DDI 的路不同，前提各写各的，所以按 `HwSch` 拆成两片；场景一步相同，判据只在 `closed` 一项上不同
    （`tdr-close` 另认情形 B，`tdr-close-hwsch0` 只认情形 A，见下文判读表）：
    - `tdr-close`：`HwSch` 取缺省 1（硬件调度，不写开关）。系统不判单个上下文的超时，挂死由驱动的作业超时抓到
      （[故障检测](../../../kmd/recovery/fault-detection/design.md#3.7%20硬件调度下作业超时到期的改判)）：杀组后报
      `hwq: GPU_ENGINE_TIMEOUT (node 0 engine 0): group killed by the driver (<原因>)`，系统随后调 `ResetHwEngine`（每次一行
      `hwq: reset hw engine node 0: <n> group(s) terminated, …`，开关为 0 时以 `escalate to adapter reset` 结尾），系统升级
      整卡复位。前提 `recovered` 要这两种行至少一行。硬件调度下驱动上报 `GPU_ENGINE_TIMEOUT` 后，系统把挂死进程的设备标成
      挂死，DWM 重新合成，自己在复位前约 300 ms 发一笔 flip 关掉叠加层（12-26 19:17 实例见下文判读表）；复位时叠加层已
      不在屏上，`(tdr reset)` 行报 `overlay windows closed: none … 1 overlay record(s) cleared`，因此这一片的 `closed` 除
      原来的复位关窗名单（情形 A）外还认复位前被 close flip 关掉（情形 B）。软件调度 `tdr-close-hwsch0` 没有这一步，
      只认情形 A。
    - `tdr-close-hwsch0`：另写开关 `HwSch` = 0（软件调度），系统按节点的 `TdrDelay` 判超时、调 `ResetEngine`，前提
      `recovered` 要 `E tdr: ResetFromTimeout:` 行。

    `Mpo` 取缺省值 1，不写开关。显示器接哪个口不限：叠加平面落在
    哪个源、哪个口、哪个窗口随接线与窗口分配变（开发板实测：主显示器在源 0、第二个口，叠加窗口是 ESMART0；更早的
    接线是源 1、第一个口、CLUSTER3），切片从日志里读，不写死。场景一步：
    1. 运行 `d3d11probe -mpo -size 960x540 -hold 40`，从内核日志文件 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log`
       等探针那个平面（`src 0,0,960,540`）在层 1 或层 2 开着的平面行
       `disp.mpo: flip3 source <n> <pass|set> #<m> plane <i>: layer <1|2> enabled 1 … window <窗口>, … src 0,0,960,540 dst …`
       与同一笔的首行（最多 30 秒）。首行有两种，出自同一个格式串：叠加层打开或关掉的那一笔每次都写
       `disp.mpo: flip3 source <n> set #<m> (Mpo 1): overlay layers 0x0 -> 0x1, <k> plane(s) in the call, port <p>, …`；
       `disp.mpo: flip3 source <n> pass #<m> (Mpo 1): <k> plane(s) in the call, port <p>, …` 每源前 16 笔逐笔写、之后
       每 256 笔写一笔。只认探针自己的平面：开发板实测探针启动前后另有一个 524x472 的叠加平面开了约 3 秒又关掉，按它
       注入时复位那一刻已经没有开着的叠加窗口。认出后写一行 `overlay on screen: source <n> port <p> window <窗口> (flip3 <pass|set> #<m>)`。
    2. 30 秒内没有上屏时不注入，写一行 `no hang injected: …`：等待期间见到多平面核对的拒绝行
       （`disp.mpo: check source <n> rejected (Mpo 1): …`）时接那一行，例如第二个口没有 Cluster 窗口时 AFBC 平面被拒
       （`… window ESMART0, field window for the layer, value 2 (0x00000002); an afbc plane needs a cluster window; …`）。
    3. 上屏之后在子进程里运行一次 `gpudiag.ps1 disp`，只留 `mpo port<P>: source <S>, <n> plane(s), overlay <窗口> (enabled 1), …`
       两行（驱动当时报的口与叠加窗口，只记读数，与 `overlay` 一行对照）；随后运行 `d3d12probe -hang`，每秒读一次日志，
       等到 `-hang` 之后的 `tdr: RestartFromTimeout done` 行数达到挂起的适配器数（`D12P-HANG a<n> step=hang_submit PASS`
       的行数），至多 65 秒；写一行
       `MPO-TDR d3d12probe -hang exit <e>, <n> hung adapter(s); after <s> s: <a> ResetFromTimeout line(s), <b> RestartFromTimeout done line(s), <g> GPU_ENGINE_TIMEOUT or ResetHwEngine line(s) (<g1> GPU_ENGINE_TIMEOUT, <g2> ResetHwEngine), <c> ResetEngine escalated to adapter reset, <d> single-engine reset(s) done`
       与 `-hang` 的结果行，然后结束探针，不等它的静止段走完。
    等叠加平面与超时恢复都读日志文件而不读 `gpudiag log`：`gpudiag` 经 `[Console]::Out` 直接写标准输出，同一进程里
    经管道取不到（开发板实测：日志全文进了场景输出，比较用的变量为空）；`gpudiag disp` 在子进程里运行是同一个原因。
    判：
    - 场景输出有 `D12P-HANG a<n> step=hang_submit PASS`；内核日志有 `tdr: ResetFromTimeout done`；
    - 有 `disp.mpo: planes reset (tdr reset): overlay windows closed: …`，并满足下面任一情形：
      - 情形 A（`tdr-close` 与 `tdr-close-hwsch0` 都认；`tdr-close-hwsch0` 只认这一种）：关掉的窗口清单
        （`port <口> <窗口>[, …]`）里有场景记下的 `port <p> <窗口>`，桌面窗口一项是当时的桌面窗口；
      - 情形 B（仅 `tdr-close`）：复位前叠加层已被同一口的 close flip 关掉，close flip 行
        `disp.mpo: flip3 source <n> set #<m> (Mpo 1): overlay layers 0x<…> -> 0x0, … port <p>,` 在前提行之后、
        `planes reset (tdr reset)` 行之前，且复位行报至少一条 `overlay record(s) cleared`（`[1-9]\d*`）；
    - 之后有 `disp.mpo: planes reset (tdr restart): overlay windows closed: …` 与 `tdr: RestartFromTimeout done`，
      Linkr 截图是桌面、不是整屏黑。
    三种情形不判 FAIL：叠加平面被拒判 `SKIP`，原文接被拒的那一行；探针的叠加平面没有上屏，或注入之后没有走到前提要的
    那一路（`tdr-close`：没有 `GPU_ENGINE_TIMEOUT` 行也没有 `ResetHwEngine` 总结行；`tdr-close-hwsch0`：没有
    `E tdr: ResetFromTimeout:` 行），由场景一步的两个前提判 `INVALID`，原文接场景输出的读数；没有显示路径由前提核对判
    `INVALID`。
    画面：`d3d11probe -mpo` 在屏幕正中开一个 960×540 的深灰窗口，窗口里一个 48×48 的青绿方块缓慢平移；叠加平面
    上屏后数秒内注入，1 秒内的大面积变化少于 3 次，不闪烁。每次整卡复位屏幕黑一次（约 1～2 秒，两次相隔数秒），
    随后桌面回来。判据见[画面安全的测试](../../../testing/display-safety.md)。
    结果行的判读见下文"复位关窗切片的判读"。
    > 注意：超时恢复与重启 GPU 设备时 `C:\Windows\LiveKernelReports` 下多一份 0x1A8 转储，这是 dwm 请求的
    > 黑屏实时转储，不是驱动故障，见[桌面窗口管理器 dwm](../../../external/dwm/README.md#重启%20GPU%20设备时的黑屏实时转储)。
11. 接口 3.2 变体：装 3.2 的包开机，取内核日志。判：有 `qai: multi-plane overlay support 1, max 1 plane(s) … primary plane only …`
    （`Mpo` = 0 或池不够时）；前 6 次第 3 版调用各有一组 `disp.mpo: flip3 source <N> raw #<n>` 原始参数行，其后 4 次关平面
    调用也各有一组；行里的分类与 `present id` 用来判断系统发的是呈现还是系统关平面。桌面能否出现的判据见
    [接口版本升级的测试](../../../kmd/lifecycle/ddi-upgrade/testing.md#级别%2032%20的显示路径)。
12. 叠加平面的 AFBC：`DeskCluster` = 3、`Mpo` = 1、`HwCursor` = 0；用户态的 AFBC 主表面缺省打开，不设任何开关。重启
    开发板，用户态日志有 `afbc primary: on (env RK_UMD_AFBC_PRIMARY=(unset)): …`，运行 `d3d11probe -mpo -display <第一个口> -seconds 6 -hold 20`。判：
    - `disp.mpo: flip3 … pass` 行的层 1 窗口是 CLUSTER3，`flip3 … rejected` 没有一条原因是
      `an AFBC plane cannot be scanned on an Esmart window`；
    - `gpudiag rphys` 读 CLUSTER3 的 `AFBCD_CTRL`（`0xFDD9166C`）为 `0xD4`（10 位格式 `0xC8`）、`CLUSTER_CTRL`
      （`0xFDD91700`）的 bit1 为 1；
    - Linkr 截图与运行前一致（探针的静止画面），`gpudiag disp` 的 `mpo port0` 行 `win_en` 为 1；
    - 10 分钟内没有超时恢复。回退：删 `Mpo`，重启开发板；探针进程设环境变量 `RK_UMD_AFBC_PRIMARY` = `0` 运行（现行的
      关闭写法，只对设了它的进程生效——叠加平面由探针进程建，dwm 的主表面不受影响），用户态日志有
      `afbc primary: off (env RK_UMD_AFBC_PRIMARY=0): …`，再运行一次同上探针，
      `AFBCD_CTRL` 的格式码不再是 `0xD4`（线性表只写行缓冲半块位），画面照旧。判完去掉环境变量再运行一次，确认回到 AFBC。
13. 只提层 0 的翻页：`Mpo` = 1，运行图样短片（静止灰色渐变上一个 32×32 白色方块右移，不闪烁）。先让遮挡窗口开着，
    再关掉遮挡窗口，约 2 秒后取 Linkr 截图。判：
    - 遮挡前后一致：灰色窗口在视频之上；
    - 关掉遮挡窗口之后桌面与视频都正常显示，没有黑块或整片透出背景色；
    - 内核日志没有 `disp.mpo: flip3 … rejected`、没有超时恢复；出现
      `disp.mpo: flip3 source <N> port <P>: layer 0 only, layer 0 <hidden|opaque|premultiplied> -> …` 时，同一时刻
      截图里的桌面可见。这一行没有出现时记"只提层 0 而层 0 状态改变的翻页没有触发"，这一支的正确性由 `DSP-MPO-FLIP desk only`
      核对。

14. 路径缩放与复制：只用 Pixio、桌面 1920×1080、目标 3840×2160，浏览器全屏播放约 30 秒，视频铺满整个屏幕；
    打开浏览器与窗口播放时没有错位，日志有 `plane 1 -> port 0 dst 0,0,3840,2160 (scale 0x7ff7 0x7ff0)`。
    窗口输入对应 `dst 186,0,3256,2008 (scale 0x7ff5 0x7fef)`。改回复制模式后运行
    `d3d11probe -mpo -display 1 -hold 20`：`TEST mpo PASS`，Linkr 的叠加区域由 DWM 合成而不是纯黑，内核日志
    `E` 行为 0，复制源的 `clone` 原因只写第一次。
15. 叠加窗口的分派与 YUV 平面（扩展模式，两个口都接）：`d3d11probe -mpoyuv -display 1 -fmt nv12 -cs 8 -seconds 3
    -hold 15`，紧接 `d3d11probe -mpo -display 1 -seconds 3 -hold 5`。判：
    - 第一次的 `flip3` 平面行 `layer 1 … window ESMART2`，补充行 `plane <i> layer 1 window ESMART2 yuv NV12 y2r 1
      csc bt709l uv 0x<色度地址>`；静止段 `gpudiag vop2` 的 ESMART2 开着、CLUSTER3 关着；
    - 两次之间层 1 关过时没有 `moved` 行；没关过时有 `layer 1 moved from ESMART2 to CLUSTER3`；
    - 第二次的 `flip3` 平面行是 `window CLUSTER3`，拒绝 0；
    - 之后 `pnputil /restart-device ACPI\RKCP3005\0` 一次：起来后 `gpudiag vop2` 两个叠加窗口都关，
      ESMART2 的 `uv_swap 0 y2r 0`（关窗的两笔清掉了这两位）。

16. 源只接 Type-C 的 DP 输出（切片 `dp-source`）：扩展模式，一台显示器接 HDMI 口作主显示器，另一台经 USB-C 接 DP。目标 2 没有叠加图层池，只接目标 2 的源只有桌面一层。在 DP 的显示器上运行 `d3d11probe -mpo -display <DP 的显示器> -seconds 6 -hold 10`。判：
    - 探针 `TEST mpo PASS`；呈现统计 `mpo mode composed=<大于 0> overlay=0`，全程合成；
    - 这个源没有任何层 1 以上 `enabled 1` 的 `flip3` 平面行；内核日志没有 E 级行、页错误与超时恢复；
    - 只记录：多平面核对求不到端口的 W 行（`… has no port: … the source feeds target 2 (displayport) only and has no overlay pool`）与源 2 的 `check source 2 accepted: one plane on layer 0; …`，两行每个源每次加载只写第一次。
    DP 上没有显示器时整片判 SKIP。

### 复位关窗切片的判读

第 10 条的两片 `tdr-close` 与 `tdr-close-hwsch0` 的结果行（编号前缀 `DSP-MPO-FLIP:tdr-close.` 与 `DSP-MPO-FLIP:tdr-close-hwsch0.`）按下表对照。切片的前提核对至少一个显示路径，不成立时不运行。开关组的 `switch.EngineReset` 与 `restart.on` 两行是运行器写开关、重启 GPU 设备的结果。`overlay` 一行（INFO）是场景记下的源、口、窗口与认出的那一笔，`disp` 一行（INFO）是注入前 `gpudiag disp` 读回的口与叠加窗口，`flip3` 一行（INFO）是内核日志里第一行 `pass` 或 `set` 首行的原文，`tdr` 一行（INFO）是场景的 `MPO-TDR` 读数，`escalate` 一行（INFO）是第一行升级整卡复位的原文；`closed` 判的口与窗口取自 `overlay` 一行，`closed` 的 FAIL 原文里的正则与条件写出了这两个值。`tdr-close-hwsch0` 只认复位行里的关窗名单（情形 A），`tdr-close` 认情形 A 或复位前叠加层已被同一口的 close flip 关掉（情形 B）；区分 `closed` FAIL 的三种原因还要看 `overlay`、`flip3` 两行与内核日志（`scene-klog`）里的前提行、关窗 flip 行、复位行与其中的 `overlay record(s) cleared` 读数。

| 读数 | 结论 |
|---|---|
| `rejected` SKIP，原文接 `no hang injected: the overlay plane was rejected: …` | 探针的叠加平面被多平面核对拒绝，没有开着的叠加窗口可关，没有注入。接的那一行写出被拒的平面、层、窗口、字段与原因；AFBC 平面分到没有 Cluster 窗口的口（`an afbc plane needs a cluster window`）属设计行为，显示器接到有 Cluster 窗口的口再跑 |
| `premise.onscreen` INVALID，场景输出是 `no hang injected: no flip3 pass or set line …` | 30 秒内探针的叠加平面没有上屏、也没有拒绝行，没有注入。`premise.recovered` 随之同样 INVALID；查内核日志的 `flip3 … rejected` 行与系统是否把探针的窗口交给桌面合成 |
| `tdr-close` 的 `premise.recovered` INVALID，原文的 `MPO-TDR` 读数是 `0 GPU_ENGINE_TIMEOUT or ResetHwEngine line(s)` | 硬件调度下驱动没有把挂死报给系统，关窗代码没有被测到。开发板实测（2026-12-26）：作业超时的抢占探测挂起期间各 CS 报 `CS_FAULT` 0x69、驱动判 `job timeout probe passed`，应用的围栏照样完成（探测判定漏看了挂起在途期间已被应答的 `CS_FAULT`，后来的修正改的就是这一处）；读数里 `ResetEngine escalated` 不为 0 时板上其实是软件调度（看 `HwSch`） |
| `tdr-close-hwsch0` 的 `premise.recovered` INVALID，原文的 `MPO-TDR` 读数是 `0 ResetFromTimeout line(s)` | 注入没有引出超时恢复，关窗代码没有被测到。读数里 `single-engine reset(s) done` 不为 0 时开关 `EngineReset` 没有生效（看 `switch.EngineReset` 一行与开关组重启的内核日志里 `start device: engine reset <n>` 一行）；`hung adapter(s)` 为 0 时 `-hang` 没有提交成挂死作业，看场景输出的 `D12P-HANG` 行 |
| `overlay` 与 `disp` 两行的口或窗口不同 | 只记读数，不改变判定：`closed` 按 `overlay`（内核日志里放行那一笔的窗口）判。两行不同说明 `gpudiag disp` 读到的是注入前另一时刻的分配，按 [design.md](design.md#复位时关掉全部叠加窗口) 对照池的启用记录 |
| `reset` FAIL | 有超时恢复的 `E tdr: ResetFromTimeout:` 行，但整卡复位没有做完：看 `tdr:` 行与设备状态 |
| `closed` PASS（情形 A，`tdr-close` 与 `tdr-close-hwsch0` 都认） | 内核日志的 `disp.mpo: planes reset (tdr reset): overlay windows closed: …` 一行的关窗名单（`port <口> <窗口>[, …]`，以逗号或分号结束）里有 `overlay` 记下的 `port <口> <窗口>`；桌面窗口一项是当时的桌面窗口。软件调度 `tdr-close-hwsch0` 只认这一情形，不放宽。开发板实测（12-26 19:17 同批 `tdr-close-hwsch0`）：`scene.txt:2` 是 `overlay on screen: source 0 port 1 window CLUSTER0 (flip3 pass #1)`，`scene-klog.txt:2139` 30292.371 是 `disp.mpo: planes reset (tdr reset): overlay windows closed: port 1 CLUSTER0; 7 write(s), CFG_DONE on port mask 0x2; 3 overlay record(s) cleared, …` |
| `closed` PASS（情形 B，仅 `tdr-close`） | 情形 A 没命中（`(tdr reset)` 一行常是 `overlay windows closed: none (no overlay window was open)`，也可能是别的口或窗口），但复位前叠加层已由同一口的 close flip 关掉，且三条都成立：同一口有 `disp.mpo: flip3 source \d+ set #\d+ \(Mpo 1\): overlay layers 0x[0-9a-f]+ -> 0x0, .* port <口>,`；这一行在前提行（`hwq: GPU_ENGINE_TIMEOUT (node N engine N): ` 或 `hwq: reset hw engine node N: …`）之后、`planes reset (tdr reset)` 行之前；复位行报 `[1-9]\d* overlay record\(s\) cleared`（至少清掉 1 条叠加记录）。硬件调度下驱动上报 `GPU_ENGINE_TIMEOUT` 后约 41 ms 系统把挂死进程的设备标成挂死，DWM 重新合成并发这笔 flip 关掉叠加层，比复位早约 300 ms。12-26 19:17 实例（证据目录 `tdr-close/`）：`scene.txt:2` 是 `overlay on screen: source 0 port 1 window CLUSTER0 (flip3 pass #1)`；`scene-klog.txt:693～694` 30244.281 是前提行 `sched: group 4106 killed … report GPU_ENGINE_TIMEOUT` 与 `hwq: GPU_ENGINE_TIMEOUT (node 0 engine 0): group killed by the driver (firmware progress timer) (engine timeout #1)`；`698～701` 30244.322 是 `disp.mpo: flip3 source 0 port 1: overlay CLUSTER0 closed, no layer lands on it …` 与 close flip `disp.mpo: flip3 source 0 set #2 (Mpo 1): overlay layers 0x1 -> 0x0, 2 plane(s) in the call, port 1, … layer 1 closed …`，plane 1 是 `enabled 0 … window none`（B 认的是 `set #2` 这一行，`port 1` 与 `overlay` 的口一致）；`704～719` 30244.573 是 `ResetHwEngine` 与 `ResetEngine node 0 engine 0 -> STATUS_UNSUCCESSFUL (escalate to adapter reset)`；`728` 30244.619 是 `tdr: ResetFromTimeout: engine 1`；`730` 30244.623 是复位行 `disp.mpo: planes reset (tdr reset): overlay windows closed: none (no overlay window was open); 0 write(s), CFG_DONE on port mask 0x0; 1 overlay record(s) cleared, …` |
| `closed` FAIL，叠加层在复位时还开着却没被关掉（复位行没把它列入关闭清单，也没有复位前关掉它的 flip） | `closed` 的 FAIL 原文指出情形 A 的正则没有命中、情形 B 的 close flip 行没有命中；`overlay`、`flip3` 两行与内核日志里这扇窗仍是开着的（平面行 `enabled 1 … window <窗口>`，其后没有同一口把它关掉的 `overlay layers 0x… -> 0x0` flip 行，`disp` 行也读到 `overlay <窗口> (enabled 1)`），而 `(tdr reset)` 一行是 `none (no overlay window was open)` 或关掉的是别的口或窗口（名单不含本口窗口）。对照 `overlay`、`flip3` 与 `(tdr reset)` 一行的窗口，按 [design.md](design.md#复位时关掉全部叠加窗口) 的清单排法查复位清单的候选（池启用记录与翻页记录）为何与上屏时的窗口不一致 |
| `closed` FAIL，复位前已被 flip 关掉，但 B 的某条件不满足（仅 `tdr-close`；`tdr-close-hwsch0` 不放宽） | `overlay`、`flip3` 行与内核日志里有同一口关掉这扇窗的 `flip3 source <n> set #<m> (Mpo 1): overlay layers 0x… -> 0x0 … port <口>,`，但 `closed` 的 FAIL 原文指出 B 的那一条没满足：关窗行不在前提行（`hwq: GPU_ENGINE_TIMEOUT (node N engine N): ` 或 `hwq: reset hw engine node N: …`）之后、`planes reset (tdr reset)` 行之前（次序项报 `order violated: Before did not precede After` 或 `no line matching Before`/`After`），或 `(tdr reset)` 行的 `overlay record(s) cleared` 是 0（`0 overlay record(s) cleared`，`[1-9]\d*` 不命中）；`tdr-close-hwsch0` 只认情形 A，见到这种关窗行也判 FAIL。前者对照前提行与复位行的行号/时刻，看关窗行是否夹在两者之间；后者查复位前有没有别的一笔把叠加记录先清掉（[design.md](design.md#复位时关掉全部叠加窗口) 的记录清法）。12-26 实例里 `698` 行 `disp.mpo: flip3 source 0 port 1: overlay CLUSTER0 closed, no layer lands on it` 只是旁注，B 认的是 `699` 行 `set #2` 那一笔 |
| `closed` FAIL，从头就没打开（没有打开记录或证据） | `closed` 的 FAIL 原文里 A、B 都未命中；`overlay`、`flip3` 读数与内核日志里没有这扇窗的打开记录（平面行没有 `enabled 1 … window <窗口>`，也没有 `overlay layers 0x0 -> 0x1` 一笔），`(tdr reset)` 一行是 `none (no overlay window was open)` 且 `0 overlay record(s) cleared`（没有 `[1-9]\d*`），日志里也没有同一口的关窗 flip。多半是内核日志在注入前被截断或轮转、场景记的窗口并非驱动放行过的叠加层：核对 `overlay` 行与 `premise.onscreen` 行出自的 `flip3` 行及 `scene-klog` 的开头。不按"开着未关"处理 |
| `tdr-close-hwsch0` 的 `closed` FAIL，`(tdr reset)` 一行是 `none (no overlay window was open)` | 软件调度下这一片只认情形 A：超时恢复时叠加窗口已经关了，复位时没有关窗名单。查超时恢复之前有没有 `disp.flip: mpo… all planes off` 一行。系统在超时恢复之前同样先关叠加层时，本项平时走不到，写进模块的限制并删去本切片 |
| `restart` 或 `recovery` FAIL | 没有走到 `RestartFromTimeout` 的关窗一段或没有做完：整卡复位没有做完，看 `tdr:` 行与设备状态 |
| 以上各项 PASS，Linkr 截图是整屏黑 | 关窗的写入没有生效：按[排障](troubleshooting.md)"超时恢复之后整屏全黑"一行，对照 `gpudiag vop2` 的 `win_en` |

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module DSP-MPO-FLIP[:<切片名>]` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

`源码` 行只列本模块的两个实现文件。`driver/dispout_flip.c` 的翻页本体归[翻页](../../scanout/flip/README.md)，`driver/dispout_hwfq.c`、`driver/ddi.c`、`driver/qai.c` 还有别的模块的代码，都不写进来。`driver/dispout_mpo_calc.c` 同时含[YUV 平面](../yuv-planes/README.md)的实现，两个模块的改动互相让对方的读数变旧，这一层无法再细分。

判据文件 `board-checks.psd1` 现有三片：`tdr-close`（硬件调度）与 `tdr-close-hwsch0`（软件调度）判开发板判据第 10 条（超时恢复时关掉叠加窗口），`dp-source` 判第 16 条（源只接 DP 输出时只有桌面一层、全程合成）。开发板判据的其余各条在判据文件里还没有切片。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_mpo.c`、`gpu-win:driver/dispout_mpo_calc.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `tdr-close` | 切片 | `DSP-MPO-FLIP:tdr-close` | — |
| `tdr-close-hwsch0` | 切片 | `DSP-MPO-FLIP:tdr-close-hwsch0` | — |
| `dp-source` | 切片 | `DSP-MPO-FLIP:dp-source` | — |

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-24 | 0.0.1024.805 | 两台扩展、新路径。光标移到源 1 三次、主屏运行 vkswap，翻页计数 186 → 592 → 796，拒绝一直是 0。存档的两次快照都是 `flip 184 / reject 0`、第 3 版 `v3 count 174 / off 1 / reject 0`。第一个口（源 1）是扩展桌面，任务栏时钟走到 8:33，源 1 的翻页没有阻塞 |
| 2026-10-28 | 0.0.1028.1229 | 探查档（`Mpo` = 2）：dwm 第一帧之后约 2 秒超时恢复，反复后蓝屏 `0x116`；原因是完成上报报成 `CRTC_VSYNC` |
| 2026-10-29 | 未生成驱动包 | 改报带 `PresentId` 的完成通知；主机单测 0 FAIL，板上未验证 |
| 2026-10-29 | 未生成驱动包 | 两个平面一笔提交：写清单 16 笔的主机单测全过（`hosttest_mpo` 221 条），板上未验证 |
| 2026-10-29 | 未生成驱动包 | 小修：平面 0 按单平面核一遍、桌面地址写前先核、混合值单判一条原因、池的 `State` 按返回值填；主机单测 0 FAIL（`hosttest_mpo` 222 条），板上未验证 |
| 2026-10-29 | 未生成驱动包 | 关平面与平面数变化：关窗口的写清单与放行的平面数的主机单测全过（`hosttest_mpo` 245 条，新增 `DSP-MPO-FLIP close` 23 条），板上未验证 |
| 2026-10-29 | 未生成驱动包 | 小修：关窗口的清单带本口、放行判据排在"平面数变少"之前、放行数的拒绝按（源，原因）仅写第一次、关门不再看启用标记；主机单测 0 FAIL（`hosttest_mpo` 247 条，`DSP-MPO-FLIP close` 25 条），板上未验证 |
| 2026-10-31 | 未生成驱动包 | 三平面与按窗口类别：双叠加平面的写清单（Cluster 12 笔进翻页，之后 13 笔）、按层关窗与确认、桌面 MST 偏移按类别；主机单测 0 FAIL（`hosttest_mpo` 362 条），板上未验证 |
| 2026-11-01 | 0.0.1101.9 | `DeskCluster` = 3、`Mpo` = 1、第一个口单屏：核对放行两个平面，之后第 3 版翻页收下 4 次两平面提交（`flips 4`、CLUSTER3 的 MST 是探针缓冲 `0xd87d1000`），拒了 48 次（`v3 … reject 48`、`mpo: rejects 0`），内核日志没有一行原因；约 3 秒后超时恢复，探针 `overlay=0`、第 14 秒结束 |
| 2026-11-01 | 0.0.1101.753（未上板） | 层号按核对与翻页共用的函数归位，仅换叠加平面的翻页与没提的层照旧显示，每次拒绝经日志环写原因；主机单测 0 FAIL（`hosttest_mpo` 436 条，`DSP-MPO-CHECK layers` 26 条），板上未验证 |
| 2026-11-08 | 30.0.1108.543 | 缺省档（只接第一个口）：`d3d11probe -mpo` 短测与静止 10 分钟 `flips 19970 rejects 0`，重启 GPU 设备后桌面回来。未通过：TrackMania 一笔层 0 关、层 1 在 CLUSTER3 之后超时恢复，恢复后叠加窗口没关，整屏全黑，之后几分钟系统不再发第 3 版翻页（复位路径不关叠加窗口） |
| 2026-11-08 | 30.0.1108.623 | `d3d11probe -mpo` 第一个口 `flips 968, rejects 0`；`-dflip` `RESULT pass=3 fail=0` |
| 2026-11-08 | 30.0.1108.649 | 多平面对照：`-dflip` `pass=3 fail=0`，`flips 968, rejects 0` |
| 2026-11-09 | 未生成驱动包 | 叠加平面按分配的布局选写表（Cluster 的 AFBC 20 笔、Esmart 拒 AFBC、整张清单 40 笔）；主机单测 0 FAIL（`hosttest_mpo` 691 条，`DSP-MPO-AFBC flip afbc overlay` 16 条），板上未验证 |
| 2026-11-22 | 未生成驱动包 | 叠加窗口按这一次调用分派，换窗口时同一笔关旧窗口；YUV 平面经 Esmart 的 14 笔写表扫描，色度地址取分配首地址加色度起点；Esmart 关窗两笔；主机单测 0 FAIL（`hosttest_mpo` 1239 条，`DSP-MPO-YUV yuv flip` 19 条），板上未验证 |
| 2026-12-06 | 30.0.1206.1242 | 切片 `tdr-close` 通过：叠加窗口在屏上（`overlay on screen: source 0 port 1 window ESMART0`）时注入故障让整卡复位，复位路径关掉叠加窗口（`overlay windows closed, commit seq 2019`），探针 `RESULT pass=18 fail=0`。11-08 那一行的整屏全黑（复位路径不关叠加窗口）没有再出现 |
| 2026-12-10 | 30.0.1209.2345 | 切片 `dp-source` 通过：Linkr 接第二个口作主显示器（源 0），Pixio 经 USB-C 接 DP（源 1、目标 2），各 1920×1080 扩展。探针输出逐个记：DP 那台 `SupportsOverlays=0`、`CheckOverlaySupport flags=0x0`，主显示器 `SupportsOverlays=1`、`flags=0x2`；DP 上 `-mpo` 移动 6 s、静止 10 s，`TEST mpo PASS`，`mpo mode composed=15 overlay=0`；源 1 没有层 1 以上开着的翻页，内核日志 E 行 0、故障 0。`has no port` 与 `check source 2 accepted` 两行本次加载更早已写过，这一次没有再写 |
