# Cluster 窗口写表的测试

## 单元测试

- 组名 `DSP-MPO-AFBC cluster`，在 `test/disp/mpo_cluster.c`，随 `test/run-disp.ps1` 的 `hosttest_mpo` 一支编译运行（`TestMpoCluster`）。
- 覆盖：
  - CLUSTER1、CLUSTER2、CLUSTER3 各按 1920×1080、行距 7680 打开一次，13 笔写清单逐笔核对偏移、掩码与值，含
    `CLUSTER_CTRL` 的总线位（CLUSTER1 为 0，CLUSTER2、CLUSTER3 为 1）、`WIN_TRANSFORM_OFFSET` = 0 与 `AFBCD_CTRL`
    的行缓冲半块位。
  - CLUSTER0（目标 2 的桌面窗口）同参数打开一次：13 笔落在 `0x1000`～`0x1100`，`CTRL2` 写 `0x62`（2/3），
    `CLUSTER_CTRL` 的 AFBC 位 0、总线位 0；与 CLUSTER1 同一组入参逐笔比，掩码与值全部相同、偏移每笔差 `0x200`
    （两处只有块基址不同）。
  - 行缓冲半块那一笔：CLUSTER1 落在 `0x126C`、CLUSTER2 落在 `0x146C`、CLUSTER3 落在 `0x166C`，掩码与值都是 `0x80`；
    同一用例断言"最后两笔仍是使能笔"（倒数第二笔是 `CLUSTER_CTRL`、倒数第一笔是 `WIN_CTRL0` 的 bit0 加 bit14），
    第一个口换桌面窗口的"在等"表按这条清位。
  - 电源核对：`SYS_STATUS0` 取板上的 `0x00001002`（放行，开发板实测），bit10 置 1（拒 CLUSTER2，写明本域）、
    bit8 置 1（拒 CLUSTER1～3，写明父域）。
  - 缩放 1:1、4 倍放大、4 倍缩小放行，4.01 倍拒绝；拒绝时一笔不写。
  - 关窗口的两笔（含 CLUSTER0 的 `0x1000`、`0x1100`）、Esmart 窗口与空入参的拒绝。
  - `RkgDispCalcMpoWinIds` 的读通道号表（CLUSTER0 2/3、CLUSTER1 6/7、CLUSTER2 2/3、CLUSTER3 6/7、ESMART2 `0x0C`/`0x0D`，
    未定义的窗口号不在表里）与"当前桌面窗口"到 MST 偏移的换算（`RkgDispCalcDeskMstOff`，CLUSTER1 = 块基址 + `0x10`）
    两处交叉核对；第二个口绑 CLUSTER1 时 `CTRL2` 写 `0xE6`、换基址写 `0x1210` 的取值由这两条与 `DSP-MPO-AFBC desk cluster` 共同钉住。
- 同一支可执行文件的另外两组也覆盖这张表：`DSP-MPO-FLIP flip` 的三平面清单里 CLUSTER3 的 13 笔（含 `0x166C`）与整张清单
  33 笔（线性三平面时；容量按 AFBC 的 40 笔，见下一节）；
  `DSP-MPO-AFBC desk layer` 的换模式第 6 步两张全量写表（13 笔；"在等"表保留行缓冲半块位、仅清最后两笔使能位）。

## AFBC 写表（`DSP-MPO-AFBC cluster afbc`）

`TestMpoClusterAfbc`，与上面同一支可执行文件（`hosttest_mpo`）。覆盖：

- CLUSTER1、格式 21、1920×1080：20 笔逐笔核对偏移（`0x1200`、`0x1204`、`0x1208`、`0x1210`、`0x1218`、`0x1220`、
  `0x1224`、`0x1228`、`0x1230`、`0x123C`、`0x1250`、`0x1254`、`0x1258`、`0x125C`、`0x1260`、`0x1264`、`0x1268`、
  `0x126C`、`0x1300`、`0x1200`），MST 与 `HDR_PTR` 同值 `0xDF409000`，`WIN_VIR` = `0x780`，
  `AFBCD_VIR_WIDTH` = `0x00780780`，`AFBCD_PIC_SIZE` = `0x0437077F` 且等于 `ACT_INFO`，
  `AFBCD_CTRL` = `0xD4`（掩码 `0x7FC`），`CLUSTER_CTRL` = `0x0003`，最后两笔仍是使能笔。
- CLUSTER0（目标 2 的桌面窗口）、格式 21、1920×1080：20 笔落在 `0x1000`～`0x1100`（`AFBCD_CTRL` `0x106C`、
  `CLUSTER_CTRL` `0x1100`），`CTRL2` = `0x62`、`CLUSTER_CTRL` = `0x0003`（总线 0）；与 CLUSTER1 同一组入参逐笔比，
  掩码与值全部相同、偏移每笔差 `0x200`；`SYS_STATUS0` 的 bit8 置 1（父域关）时拒绝，原因本域。这一组与下面
  `DPA-OUT-TGT dp afbc` 一起钉住"目标 2 的 AFBC 主表面不被翻页拒绝"。
- 格式 32（RB 交换置 1、格式码仍 0）、格式 31（格式码 3、RB 交换置 1、`AFBCD_CTRL` = `0xC8`）、格式 35
  （格式码 3、不交换、`AFBCD_CTRL` = `0xC8`），四个取值覆盖 21、22、32、31、35 里除 22 外的四个（22 与 21 同一档，
  在 `DSP-MPO-AFBC cluster` 里已有 22 按线性表的用例）。
- 3840×2160（CLUSTER2，总线 1）：Wb = 240、`AFBCD_VIR_WIDTH` = `0x00F00F00`、`AFBCD_PIC_SIZE` = `0x086F0EFF`、
  `WIN_VIR` = `0xF00`、`CLUSTER_CTRL` = `0x2003`。
- 目标矩形不在原点（320×240 放在 (100,50)，CLUSTER3，基址 `0xDEC20000`）：`DSP_ST` 与 `AFBCD_DSP_OFFSET`
  同为 `0x00320064`，`ACT_INFO` = `0x00EF013F`，`AFBCD_VIR_WIDTH` = `0x00140140`。
- 与线性表对比：同一几何与地址时两张表的 MST、`WIN_VIR`、`ACT_INFO`、`DSP_INFO`、`DSP_ST`、`SCL_FACTOR`、
  `WIN_CTRL1`、`WIN_CTRL2`、格式码逐项相同；换写的只有 `CLUSTER_CTRL` 的 AFBC 位与 `AFBCD_CTRL` 的格式码。
- 源矩形只要求在分配之内（取值按厂商内核的算式代入算出，算式见 [platform](platform.md)）：
  - 开发板实测：源矩形 1920×1080（第一个口层 0、窗口 CLUSTER2）放在分配高按超块 16 对齐推定为 1088 的分配里——
    放行，`AFBCD_PIC_SIZE` = `0x0437077F`、`TRANSFORM_OFFSET` = 0、超块列数 120、`AFBCD_VIR_WIDTH` = `0x00780780`。
  - 源 (8,4)-(1008,504) 在 1920×1088 的分配里：`PIC_OFFSET` = `0x00040008`、`TRANSFORM_OFFSET` = `0x00040008`、
    超块列数 63、`AFBCD_VIR_WIDTH` = `0x003F0780`（头表行距仍按分配的 1920 算）。
  - 源 (24,20)-(1024,520) 同一分配：`PIC_OFFSET` = `0x00140018`、`TRANSFORM_OFFSET` = `0x00040008`、超块列数 63。
  - 源 960×540（开发板实测的 `-mpo` 叠加窗口尺寸）在 960×544 的分配里（分配高按超块 16 对齐推定）：`PIC_SIZE` = `0x021B03BF`、超块列数 60、
    `AFBCD_VIR_WIDTH` = `0x003C03C0`。
  - 源左 60（不在超块边界）：放行，`PIC_OFFSET` = `0x3C`、`TRANSFORM_OFFSET` = `12`、超块列数 61。
  - 隔行取时顶边按取行步长对齐：源上 6、隔 3 行取（`RKG_DISP_SCALE_SKIP_4`）拒绝，原因写 TRM 的 gt4 约束、字段
    `SrcRect.top` 取值 6；同一个源隔 1 行取（`SKIP_2`）放行，`WIN_CTRL1` 的 GT2 位（bit28）置起。
- 拒绝：源右 1936（越过 1920 的分配，`REJ_LAYOUT`，0 笔，原因写出源右与分配右）、格式 0、Esmart2（`REJ_WINDOW`）、
  `SYS_STATUS0` 的 bit10 置 1（`REJ_POWER`）、目标 2000 宽出屏、4.01 倍、地址没页对齐、两个读通道号相同、空指针。
- 容量：`RKG_DISP_MPO_FLIP_WRITES` = 桌面 1 +（AFBC 的 Cluster 20 + 混合器 4）+（Esmart 11 + 混合器 4）= 40。
- 写表的执行（`TestMpoClusterAfbcShadow`，检查记在本节）：单测里用一个影子寄存器模型（读回已生效的值，写进待生效的值，
  提交时整组生效），输入开发板上第二个口的 10 位 AFBC 桌面：CLUSTER1、1920×1080、格式 31、修饰符 `0x0800000000000051`
  （布局 AFBC）、行距 7680；进入前是 8 位 AFBC 桌面的开发板实测值 `WIN_CTRL0` = `0x00000001`、`AFBCD_CTRL` = `0xD4`。
  - 表本身：第 0 笔格式码（掩码 `0x3E`、值 `0x06`）与第 19 笔使能与红蓝交换（掩码 `0x4001`、值 `0x4001`）同在 `0x1200`。
  - 只按读到的值逐笔读改写（旧写法）：提交之后 `WIN_CTRL0` = `0x00004001`、`AFBCD_CTRL` = `0xC8`，与开发板读数相同，
    逐笔读回时第 0 笔（格式码）不一致。
  - 按软件缓存执行（驱动的写法，单测用同一组缓存纯函数建模）：第 0 笔写 `0x00000007`、第 19 笔写 `0x00004007`，其余 18 笔与旧写法逐笔相同；
    提交之后 `WIN_CTRL0` = `0x00004007`（`[5:1]` = 3、bit14 = 1）、`AFBCD_CTRL` = `0xC8`，20 笔逐笔读回全部一致。
  - 换回格式 21：旧写法会留下 `0x00000007`；缓存写法回到 `0x00000001` 与 `0xD4`（开发板 8 位桌面的读数）。
    从 10 位 AFBC 换到 13 笔线性表时 `WIN_CTRL0` 回到 `0x00000001`。
  - 合并规则本身：带掩码的笔、整字笔、掩码 0 的笔；空表与下标越界回读到的值；读到的值已经是本批写过的值时结果相同。
- 叠加平面（`DSP-MPO-AFBC flip afbc overlay` 的最后一条）：格式 31 的 CLUSTER3 AFBC 叠加清单在同一个模型里执行，旧写法提交后
  `WIN_CTRL0`（`0x1600`）= `0x00004001`，合并写法为 `0x00004007`，`AFBCD_CTRL` = `0xC8`。
- 选表：`DSP-MPO-AFBC desk open plan` 在 `hosttest_disp` 里逐格核对 `RkgDispCalcDeskOpenPlan`——布局（线性/AFBC/
  不认识）× 缓冲宽高是否等于新几何 × 端口（0、1、越界）；AFBC 宽高不等时回"等下一帧"，绑定、换窗与"在等"结束都据此
  决定写 AFBC 表还是线性表；两组真实几何的 AFBC 行距与总长（1920×1080 = 7680 / 8 486 400，1366×768 = 5504 / 4 293 120）
  也逐项核对。

## 应用缓冲的 AFBC 许可（`afbc overlay scanout`）

`TestAfbcOverlayScanout`，在 `test/disp/test_flip.c`，随 `test/run-disp.ps1` 的 `hosttest_disp` 一支编译运行，逐格核对
`RkgDispCalcAfbcOverlayScanout`（design.md"叠加窗口不在 Cluster 时应用缓冲退回线性"）：

- 开发板实测的两个池（`DeskCluster` 缺省 3：第一个口第一层叠加 CLUSTER3、第二个口 ESMART0）：不许可，第一个不满足的口
  为 1、窗口 ESMART0。
- 第一个口有池（叠加 CLUSTER3）、第二个口没有池：许可。
- 两个口都没有池（`Mpo` = 0）：不设条件，许可；没有池的口的窗口不读（填 ESMART3、ESMART0 也许可）。
- 两个口都是 Esmart 叠加：第一个不满足的口为 0、窗口 ESMART3。
- CLUSTER0（编号 0）有池：不在 CLUSTER1～3 之内，不许可，窗口 0（有无池单独传，不用窗口编号 0 当"没有池"）。
- 两个口的第一层叠加都是 Cluster：许可。

用户态的读法（新位的同值、旧内核退回、原因串的口号与窗口名）由 mesa 的单测核对，见
[AFBC 主表面](../../../d3d-umd/present/afbc-primary/README.md)的"测试"一节。

## AFBC 布局带缩放的单测

`TestDeskAfbcScale`，在 `test/disp/test_flip.c`，紧接 `TestFlipAfbc` 调用、检查记在 `DSP-MPO-AFBC flip afbc` 一节（该节的后一段）。被测是各入口填
AFBC 写表几何入参的两个纯函数：`RkgDispCalcDeskGeomPick`（翻页写整张表时几何的来源）与 `RkgDispCalcDeskAfbcGeom`。
AFBC 写表本身在 `dispout_mpo_calc.c`，`hosttest_disp` 不链它：单测按写表的算式由入参计算几何与缩放几格
（`ACT_INFO` = `AFBCD_PIC_SIZE`、`DSP_INFO`、`DSP_ST` = `AFBCD_DSP_OFFSET`、`SCL_FACTOR_YRGB`、两个缩放模式），与同一份
几何的线性表（`RkgDispCalcLayerWindowWrites`）的同名格逐格比。覆盖：

- 第一个口，开发板实测的换模式：源 1280×720 行距 5120 → 1920×1080，缩放 4，矩形 (0,0,1920,1080)，因子 `0xAA9F`/`0xAA96`。
  翻页取记录，AFBC 入参是缓冲 = 源 1280×720、屏 1920×1080、目标 (0,0,1920,1080)；几格 `0x02CF04FF`、`0x0437077F`、0、
  `0xAA96AA9F`，与线性表相同。没有记录时按源 1:1（`DSP_INFO` `0x02CF04FF`、因子 0）。
- 第二个口，开发板实测的开机提交：源 1920×1080 行距 7680 → 3840×2160，缩放 4，因子 `0x7FF7`/`0x7FF0`。绑定按缓冲与源比
  （开 AFBC 表；与生效模式 3840×2160 比时等下一帧）；几格 `0x0437077F`、`0x086F0EFF`、0、`0x7FF07FF7`，与线性表相同，
  与改动前的板上读回（`DSP_INFO` `0x0437077F`、因子 0）不同；翻页取记录填出的入参与绑定入口逐字节相同。
- 4K 源到 1080p（Cluster，隔 1 行取）：隔行取档位传进入参，因子 `0x00002002`、竖向不缩放，与线性表相同。
- 居中 1920×1080 在 4K 上：目标 (960,540,2880,1620)，`DSP_ST` 与 `AFBCD_DSP_OFFSET` `0x021C03C0`，与线性表相同。
- 1:1（接管换窗、没有记录）：填出的值与按源宽高逐格手填的相同（1920×1080 的几格都是 `0x0437077F`、因子 0）；窗口、格式与
  地址不被改动。
- 记录不可用：源宽高与窗口记录不同、缩放计划被拒、有效区为 0 时按窗口记录 1:1；取记录时行距换成这块缓冲的行距。
- 几何不可用（空、计划被拒、源高 0）与空出参回 0，几何几格清 0。
- 线性表逐值不变：同一份板上几何的 Esmart 11 笔里 `VIR` 1280、`SCL_CTRL` `0x55`、`SCL_FACTOR` `0xAA96AA9F`、`MST`。

## 线性桌面表带缩放的单测

`TestDeskLinearScale`，在 `test/disp/test_flip.c`，紧接 `TestDeskAfbcScale` 调用，检查同样记在 `DSP-MPO-AFBC flip afbc` 一节。被测是
`RkgDispCalcDeskLinearGeom`（线性 Cluster 13 笔的几何入参，第二个口绑定 Cluster 桌面与翻页写整张线性表都经它）、
`RkgDispCalcDeskGeomPick` 与 Esmart 的 `RkgDispCalcLayerWindowWrites`。线性 Cluster 写表的几格与 AFBC 写表同一算式，单测由入参
计算。"改动前"的两种填法（绑定只填目标矩形的右下角；翻页按窗口记录的源宽高 1:1）照原样写在单测里做对照。覆盖：

- 目标矩形在原点逐值不变：第二个口绑定 CLUSTER1，开发板实测的 16:9（1920×1080 → 3840×2160）与 1:1（1920×1080）两例，入参
  与改动前的填法逐字节相同（`DSP_INFO` `0x086F0EFF`、`DSP_ST` 0、`SCL_FACTOR` `0x7FF07FF7`）。
- 目标矩形不在原点（设想值，未在开发板上验证）：源 1280×1024（5:4）行距 5120 在 1920×1080 上保持宽高比，矩形
  (285, 0, 1350, 1080)、因子 `0xF2B7`/`0xF2B6`。缩放取 4 与 SDK 的 0、254、255、1（尺寸不等）五个值，两个口、Esmart 与 Cluster
  两类窗口几何都相同。绑定 CLUSTER1：目标 (285,0,1635,1080)，`ACT_INFO` `0x03FF04FF`、`DSP_INFO` `0x04370545`、`DSP_ST`
  `0x0000011D`、`SCL_FACTOR` `0xF2B6F2B7`，与 ESMART0 的 11 笔同值；改动前的填法是 `DSP_ST` 0、`DSP_INFO` `0x04370662`。
- 翻页换布局，两个口：AFBC → 线性时整张线性表（CLUSTER1/CLUSTER2 的入参、ESMART0/ESMART2 的 11 笔）取窗口几何记录，与绑定、
  换模式第 6 步的表相同（改动前是 1:1，`DSP_INFO` `0x03FF04FF`）；线性 → AFBC 时 AFBC 入参的几格与线性表相同。
- 16:9 目标矩形在原点（开发板实测两组）：翻页的整张线性表与换模式第 6 步、绑定的表逐值相同（第一个口 `DSP_INFO` `0x0437077F`、
  `SCL_FACTOR` `0xAA96AA9F`）。
- 1:1：没有记录、1:1 的记录、源宽高对不上的记录三种，1920×1080 与 1280×720 两组，Cluster 入参与 Esmart 11 笔都与改动前的 1:1
  填法逐值相同。
- 几何不可用（空、计划被拒、源高 0）与空入参回 0，几何几格清 0，窗口、格式、读通道号与地址不动。

## 隔行取位、厂商取值与换尺寸的单测

在 `test/hosttest_disp.c`，三节：

- `DSP-MPO-AFBC cluster desktop ctrl1`（`TestDeskClCtrl1`，被测 `RkgDispCalcDeskClCtrl1`）：输入是开发板实测的 CLUSTER1 写组与读回。
  放大那一笔 `0x1000A000 -> 0x10005000（掩码 0x0000F000）` 改后写成 `0x00005000`；3840×2160 1:1 的读回 `0x10000000` 改后写成 0；
  2560×1440 缩到 720×404 的隔 1 行取仍写 `0x1000A000`；隔 3 行取写 `0x2000A000` 并清掉旧的 GT2。第一个口 CLUSTER2 的
  `0x1404` 仍是 0（只扩掩码）。CLUSTER0 的 `0x1004` 同样扩掩码并把留在寄存器里的 GT2 清掉（`0x10000000` → 0）。Esmart、别的窗口的
  偏移、整字写的一笔、空表与未定义的窗口号不改。
- `DSP-MPO-AFBC cluster afbc vendor values`（`TestClAfbcRef`，被测 `RkgDispCalcClAfbcRef`、`RkgDispCalcClAfbcRefCheck`）：CLUSTER1
  3840×2160、格式 21、修饰符 `0x0800000000000051` 的 15 项逐项等于 [platform](platform.md)"3840×2160 时与厂商内核的对照"一节的
  厂商取值；开发板实测的坏状态读回只在 `WIN_CTRL1` 上不符（`0x10000000`），把它换成 0 后全部相符；10 位桌面：同一读回的
  `AFBCD_CTRL` 换成开发板实测的 `0xC8`，按格式 31 与格式 35 算的厂商取值（`0xC8`，格式码 2 加 YTR、半块、RB 交换 0）全部相符，
  按格式 21 算的取值在 `afbcd_ctrl` 一项判不符（读数 `0xC8`）；格式 22、32 的 `AFBCD_CTRL` 是 `0xD4`；AFBC 写表不收的格式
  （23、0）回 0；第一个口 CLUSTER2 1920×1080 的
  读回（开发板实测）全部相符；CLUSTER1 2560×1440 与 1920×1080 两次绑定的写组日志（开发板实测）与厂商取值相同；1366 宽的
  超块列数向上取整；修饰符的块拆分、YTR、稀疏三位；不收的输入（32×8 超块、非 ARM、线性、`DRM_FORMAT_MOD_INVALID`、TILED、
  旋转 90/270、Esmart 与 CLUSTER0、宽高越界、容量不足）回 0。
- `DSP-MPO-AFBC desktop resize`（`TestDeskResize`，被测 `RkgDispCalcDeskFlipPlan`、`RkgDispCalcDeskTableNote`）：只换桌面尺寸
  3840×2160 → 2560×1440 → 3840×2160（开发板实测的第 20、21、22 次提交，CLUSTER1、AFBC 缓冲）。每次换尺寸之后，上一次提交的
  缓冲判 `HOLD`（`SEQ`）且不写行；第一笔带新尺寸缓冲的翻页判 `TABLE`，DPC 为这份描述写一行"写成"，之后的翻页不再写；描述
  记下 2000 ms 仍没写成时写一次 W，1999 ms 不写。
- `DPA-OUT-TGT dp afbc`（`TestDpAfbc`，被测 `RkgDispCalcWinHasAfbc`、`RkgDispCalcDirectFlipAlloc`）：四个 Cluster 窗口
  （CLUSTER0～3）都解 AFBC，Esmart 窗口与未定义的窗口号不解；8 位与 10 位 AFBC 的主表面在 CLUSTER0 上都按 `OK`
  放行（翻页不再拒绝），10 位 AFBC 在 ESMART0 上仍是"需要 Cluster 窗口"、10 位线性仍是"不能按线性扫"，8 位线性在
  CLUSTER0 上放行。10 位 AFBC 只在 Cluster 窗口上扫；两个口的桌面/叠加窗口记录不含 CLUSTER0，`DSP-MPO-AFBC` 的集合仍是
  CLUSTER1～3（`DSP-MPO-AFBC` 的 CLUSTER0 一条断言这一点）。

`test/disp/mpo_cluster.c` 另有两处锁住写表本身的 `WIN_CTRL1` 一笔：

- `DSP-MPO-AFBC cluster`（`TestMpoCluster`）：线性表 1:1 时掩码 `0x3000F000`、值 0；CLUSTER1 2560×1440 缩到 720×404 隔 1 行取时掩码
  `0x3000F000`、值 `0x1000A000`；同一窗口不隔行取时掩码不变、bit28/29 写 0。
- `DSP-MPO-AFBC flip afbc overlay`（`TestMpoFlipAfbc`）：寄存器现值带着桌面一次缩小时置的 GT2（`0x10000000`，开发板实测的 CLUSTER1 读回），
  CLUSTER3 叠加平面的 AFBC 与线性两张表各按清单读改写一遍：1:1 时 `0x1604` 只有一笔、掩码 `0x3000F000`，写后为 0；
  960×540 放大到 1920×1080 时写后为 `0x00005000`（两轴放大、GT2/GT4 为 0）。

运行：

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`hosttest_disp` 的 `DSP-MPO-AFBC`～`DSP-MPO-AFBC` 与 `hosttest_mpo` 的 `DSP-MPO-AFBC cluster`、`DSP-MPO-AFBC flip afbc overlay` 全部 ok，最后一行
`SELFTEST-DISP: PASS`。

## 开发板判据

这张表接进驱动时一起验。判据（装包后，全程不插拔线缆）：

1. 开关 `DeskCluster` = 2（第二个口）或 3（两个口）之后重启 GPU 设备。
2. `gpudiag vop2` 里被打开的 CLUSTER1（或 CLUSTER2）窗口开着、原桌面窗口 ESMART0（或 ESMART2）关着，读通道号不重号，
   驱动日志写换窗口的结果。
3. 桌面画面与换窗口前一致，没有黑屏、错位，也没有每 16 行丢 8 行的黑带（行缓冲半块位）。
4. 删掉开关重启后回到 `ESMART2`、`ESMART0` 的起点读数。

AFBC 布局带缩放（用户态的 AFBC 主表面缺省打开，不放任何开关文件；两个口都在 Cluster 桌面）：

1. 重启后读 CLUSTER1 窗口（`gpudiag rphys 0xFDD91200 0x80`）：`DSP_INFO`（`0xFDD91224`）是 3840×2160（`0x086F0EFF`），
   `SCL_FACTOR_YRGB`（`0xFDD91230`）不为 0，`AFBCD_CTRL`（`0xFDD9126C`）仍是 AFBC（`0xD4`）。
2. 第一个口换到 1280×720：Linkr 截图是按宽高比放大的整屏；读 CLUSTER2 窗口，`DSP_INFO` 是 1920×1080、`SCL_FACTOR_YRGB`
   不为 0。换回 1920×1080 后纯色判读通过。
3. 让主表面按线性建并重启：写 `DeskCluster` = 2、只保留第二个口换窗（内核经适配器私有信息报告第一个口的桌面窗口不是
   Cluster 窗口，用户态按线性建，见 [design](design.md)"桌面不在 Cluster 时用户态退回线性"一节；环境变量
   `RK_UMD_AFBC_PRIMARY=0` 只对设了它的进程生效，到不了 dwm）。桌面这时在 `ESMART2` 上（`gpudiag disp` 的 `desktop`
   字段确认），第 1、2 条的几何与缩放格读数改读桌面所在窗口的对应格（源宽高、目标矩形与缩放因子取同一份窗口几何，
   口径与 AFBC 打开时相同），只差窗口基址与格式、AFBC 几格；用户态日志有 `afbc primary: off (kernel hw flags 0x…: a
   port's desktop window is not a cluster window): …`。判完删去 `DeskCluster` 并重启 GPU 设备。

线性桌面表带缩放（目标矩形不在原点、AFBC 与线性互换）：

1. 主表面按线性建（写 `DeskCluster` = 2、只保留第二个口换窗并重启，做法同上一组第 3 条；现行没有把 dwm 的主表面单独
   关成线性的开关，环境变量只对设了它的进程生效）：第一个口换到 1280×1024（显示器模式列表没有时取一个非 16:9 的源模式），
   Linkr 截图是居中、左右黑边的保持宽高比画面，纯色判读在画面中部取色通过；桌面这时在 `ESMART2` 上，读它的 `DSP_ST`
   不为 0（线性缓冲扫在 Cluster 窗口上的那一组读数只有主机单测 `TestDeskLinearScale` 锁）。换回 1920×1080 后纯色判读通过。
2. AFBC 开（缺省；删去 `DeskCluster` 并重启 GPU 设备）：同第 1 条，桌面回 `CLUSTER2`、主表面按 AFBC 建。
3. AFBC 开：第一个口换到 1280×720 后运行 `d3d11probe -dflip`（桌面在 AFBC 与线性之间换），之后 Linkr 截图仍是整屏缩放。

第二个口桌面在 CLUSTER1 时只换桌面尺寸（`DeskCluster` 不设，第二个口接 4K 显示器，看第二个口的画面）：

1. 重启 GPU 设备：第二个口全屏正常；`gpudiag rphys 0xFDD91200 0x80` 的 `WIN_CTRL1`（`0xFDD91204`）为 0，`gpudiag rphys
   0xFDD91250 0x20` 与 `0xFDD91300 4` 的读数等于 [platform](platform.md)"3840×2160 时与厂商内核的对照"一节的厂商取值。
2. 设置页把第二个口桌面改 2560×1440，再改回 3840×2160：每次全屏正常；内核日志每次各有一行
   `disp.flip: port 1 window description of commit #<n>: the whole window table is written by a flip (buffer 2560x1440 …`
   （改回时为 `3840x2160`），没有 `port 1 window description … not written after` 的 W 行。
3. 改到 2560×1440 时读 `0xFDD91204` 为 `0x00005000`（两轴放大、GT2/GT4 为 0），改回后为 0。

应用缓冲的 AFBC 许可（`DeskCluster` 不设，`FlipTrace` = 1 并重启 GPU 设备，`dflip-trace.ps1` 录 ETW，`d3d12probe -dflip
-seconds 28`，`RK_D3D12=1`、`RK_D3D12_LEVEL=11_0`）：

1. 扩展桌面、第二个口为主屏（源 1）：内核日志有 `qai: afbc overlay scanout 1: port 0 first overlay CLUSTER3, port 1 first
   overlay CLUSTER0: …`；`displayable resource:` 行为 `layout afbc (afbc source: mode primary, kernel allows AFBC, …)`，应用缓冲
   与 dwm 的交换链缓冲都有 `CreateSharedResource #<n>: AFBC primary` 的建资源行；ETW 有 `Pinning_Stop hr=0x0`，并有
   `IndependentFlipTransition Entering=true` 或 `fDirectFlip=1`；停设备的翻页计数里可显示分配不为 0；dwm 新建的主表面仍是
   `AFBC primary`。
2. 只用第一个口：`displayable resource:` 行仍是 `layout afbc`（按每个有叠加池的口回答：第一个口 CLUSTER3，第二个口即使没有
   接显示器也答 CLUSTER0），进入叠加层 1 的独立翻转；dwm 主表面仍是 `AFBC primary`。
3. `RK_D3D12_LEVEL=11_0 d3d12probe -present` 两个架构末行与上一包相同；`d3d11probe -dflip` 进入独立翻转或直接翻转。
4. 结束后删去 `FlipTrace`，显示拓扑恢复为只用第一个口。

## 判据汇总

本表列出本模块的源码范围、本机单测（`L2`）与开发板判据切片（`切片`）：`L2` 可直接在本机运行表中命令，`切片` 可用 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module <文档号>:<切片名>` 在开发板上单独运行，详见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_mpo_calc.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |
| `caps-rgb` | 切片 | `DSP-MPO-YUV:caps-rgb` | — |
| `wb-hdr1080` | 切片 | `DSP-CLR-DEEP:wb-hdr1080` | — |
| `wb-hdr4k` | 切片 | `DSP-HDR-HDR10:wb-hdr4k` | — |

- `源码` 只写 `driver/dispout_mpo_calc.c`：Cluster 窗口的线性 13 笔与 AFBC 20 笔写表、电源核对与 AFBC 源矩形的核对（`RkgDispMpoAfbcSource`）都在这个文件。它同时含[图层池](../layer-pool/README.md)、[多平面翻页](../plane-flip/README.md)与[YUV 平面](../yuv-planes/README.md)的实现，几个模块的改动互相让对方的读数变旧，这一层无法再细分。`driver/dispout_mpo.h`（块内偏移、掩码与格式码常量）是各模块共用的头，桌面写表的执行 `RkgDispVop2WinTable`（`driver/dispout_vop2.c`）与厂商取值、隔行取位的 `driver/dispout_calc.c` 归别的模块，都不写进来；它们的取值由 `unit` 的 `DSP-MPO-AFBC` 与 `DSP-MPO-AFBC`～`DSP-MPO-AFBC`、`D150` 锁住。
- `unit` 运行 `hosttest_disp`、`hosttest_mpo` 等几支，本模块的组见上文“单元测试”与“AFBC 写表”两节；别的组失败时这一项同样不通过。
- `caps-rgb`（YUV 平面的切片）在两个口各运行一次 `d3d11probe -mpo`：内核答可以扫描 AFBC，探针的 960×540 RGB 缓冲按 AFBC 建（分配高按超块对齐为 544），同一次核对里的桌面层是 1920×1080 的 AFBC 主表面（分配高 1088）。判据要求叠加层落在第一个口的 CLUSTER3 与第二个口的 CLUSTER0、没有 `flip3 … rejected`：右、下边界不在超块边界的两个源矩形都放行（上文“AFBC 写表”一节“源矩形只要求在分配之内”），AFBC 写表在两个口的 Cluster 叠加窗口上打开。这一片也判两个口的能力行，YUV 平面的能力变了时本表同样转红。
- `wb-hdr1080`、`wb-hdr4k` 在 Pixio 那一口打开 HDR，桌面在 Cluster 窗口上按 10 位 AFBC 扫描，分别是 1920×1080（分配高 1088）与 3840×2160；画面由写回取帧按 PQ 五级判（`capprobe -method wb`），格式码、`AFBCD_CTRL`、超块列数或头表行距写错时灰块的码值或位置判不过。两片另判线路位深与信息帧，那几项归[输出位深与抖动](../../color/deep-color/README.md)与[HDR10 信令](../../hdr/hdr10-signaling/README.md)，它们转红时本表同样转红。
- 上文“开发板判据”里要看画面、读 Linkr 截图或要看第二个口的几组（换窗口后画面一致、按宽高比的整屏缩放、只换桌面尺寸）不收进本表：写表的寄存器取值由 `unit` 锁住，画面由上面两片的写回取帧判。8 位 AFBC 叠加平面的画面没有写回取帧的切片，`caps-rgb` 的 Linkr 截图只记录。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包 | 结论 |
|---|---|---|
| — | — | 写表与电源核对有主机单测；行缓冲半块位的上板判据见上节 |
| — | — | AFBC 写表只有主机单测；每帧翻页与慢路径的接线由 `DSP-MPO-AFBC`、`D112` 覆盖写清单，上板判据见[翻页的设计](../../scanout/flip/design.md)与开发板判据第 2 步 |
| — | — | AFBC 布局带缩放的几何来源只有主机单测（`DSP-MPO-AFBC flip afbc` 的后一段）；上板判据见上节"AFBC 布局带缩放" |
| — | — | 线性桌面表带缩放（翻页取窗口几何记录、Cluster 13 笔的目标矩形左上角）只有主机单测（`TestDeskLinearScale`）；上板判据见上节"线性桌面表带缩放" |
| 2026-11-17 | 30.0.1117.2049 | 应用缓冲的 AFBC 许可（`DeskCluster` 缺省）：内核写 `qai: afbc overlay scanout 0: port 1 overlay window ESMART0 (2) is not a cluster window; user mode creates application displayable buffers linear (the dwm primary surface follows the desktop window)`，`hw flags 0x25f`。只用第一个口、扩展桌面并让第二个口作主屏两种布局下，D3D12 应用缓冲都建成线性并写出口与窗口，进入叠加层 1 的独立翻转（`VidPnSourceId` 0 与 1），`layer1_displayable` 637 与 626；dwm 主表面仍是 AFBC。`d3d12probe -present` 两个架构 8/0，`d3d11probe -dflip` 进入叠加层 1 的独立翻转。 |
| 2026-11-17 | 30.0.1117.130 | 第二个口桌面在 CLUSTER1：一次换到 720×480（2560×1440 隔 1 行取）之后 `WIN_CTRL1` 的 GT2 一直留着，3840×2160 1:1 时读回 `0x10000000`，画面只占上半屏，重启 GPU 设备不恢复。改为桌面表的 `WIN_CTRL1` 一笔总盖 GT2/GT4 之后只有主机单测（`DSP-MPO-AFBC`～`DSP-MPO-AFBC`）；复验判据见上节"只换桌面尺寸" |
| 2026-11-08 | 30.0.1109.2126 | 第二个口 10 位 AFBC 桌面（HDR 打开后）：`WIN_CTRL0` 读回 `0x00004001`（`[5:1]` = 0）、`AFBCD_CTRL` `0xC8`，没有降级与拒绝行。原因是执行写表时使能笔以影子寄存器的旧值为底，盖掉了第 0 笔的格式码（见 design.md"写表的执行"）。改为合并写法之后只有主机单测，板上未验证；复验判据：HDR 打开后 `0xFDD91200` = `0x00004007`，关掉后回到 `0x00000001` |
| — | — | CLUSTER0（目标 2 的桌面窗口）用同一张表：只有主机单测（`DSP-MPO-AFBC` 的 CLUSTER0 用例与 `D150`），上板判据见 [platform](platform.md)"AFBC 时的取值与板上读数"的 CLUSTER0 一段 |
