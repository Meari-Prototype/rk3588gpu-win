# 合成后缩放的测试

本文件列开关 `PostComp` 与折算判定的主机单测、覆盖哪些取值，以及开发板判据与取证步骤。恒等判定的单测属于[能力与配置核对的测试](../caps-check/testing.md)。

## 主机单测

在仓库根目录运行：

```pwsh
pwsh -NoProfile -File test\run-disp.ps1
```

结果须为 `SELFTEST-DISP: PASS`，`hosttest_mpo` 是 0 FAIL。
本模块的用例是 `hosttest_mpo` 里的两组（`test/disp/mpo_check.c`，被测函数都在 `driver/dispout_mpo_calc.c`）：

- `DSP-MPO-PSCL post composition switch`（`TestMpoPostCompSwitch`），共 18 条，被测函数是 `RkgDispCalcMpoPostCompSwitch`。
- `DSP-MPO-PSCL post composition fold`（`TestMpoPostCompFold`），共 70 条，被测函数是 `RkgDispCalcMpoPostCompJudge`、
  `RkgDispCalcMpoPostCompMap`、`RkgDispCalcMpoPostCompFoldPlane`，以及带合成后参数的 `RkgDispCalcMpoCheck3` 与
  `RkgDispCalcMpoCheck3Groups`。映射与倍率的期望值按同一算式（向下取整）在驱动代码之外另行计算，不由被测函数生成。

### 输入

| 输入 | 来源 |
|---|---|
| 子设备号 0 与 1 | 驱动的子设备表 `RkgDispCalcChildTable`（`driver/dispout_calc.c`）在两个口都上报时的输出；`RkgDispQueryChildRelations` 把它原样上报给系统 |
| 子设备号 `0x00FFFFFF` | 设想值：高 8 位为 0 的最大取值 |
| 子设备号 `0x01000000`、`0x80000000`、`0xFF000001` | 设想值：高 8 位不为 0。本驱动不报这样的子设备号 |
| 开关取值 0、1、2、`0xFFFFFFFF` 与没写 | 注册表值的各种情形 |
| 核对里没有合成后参数，平面 0 是 CLUSTER2 上的 AFBC 分配 1920×1080、源矩形 (0,0)-(1280,720)、目标矩形整幅、拉伸质量 2 | 开发板实测：单屏虚拟模式（桌面 1280×720）取证时核对一侧的原值，见下面验证记录的第三行 |
| 1024×768 的虚拟模式在 1920×1080 上的拉伸 (0,0)-(1920,1080)、居中 (448,156)-(1472,924)、保持宽高比 (240,0)-(1680,1080) | SDK 文档的三组示例 [参考: ext-src/windows-driver-docs-ddi/wdk-ddi-src/content/d3dkmddi/ns-d3dkmddi-_dxgk_multiplane_overlay_post_composition.md] |
| S = (0,0)-(1280,720)、T = 整幅（1.5 倍），以及 2、4、4.01 倍与缩小 | 设想值：1.5 倍按上面开发板的桌面与源模式组成，系统实际没有这样给过 |
| 翻转位 1、2、3；旋转 0（未定）与 2～5；空矩形、越出模式、负坐标 | 设想值与 SDK 枚举 `D3DDDI_ROTATION` [SDK: shared/d3dukmdt.h:1276-1282] 的各个取值 |

### `DSP-MPO-PSCL post composition switch`

覆盖的用例：

1. 子设备表：两个口都上报时是 2 个子设备，`ChildUid` 为 0 与 1。
2. 开关没写：有效值 0，`VirtualModeSupport` 0，不安装 DDI，两个倍率的位型都是 `0x3F800000`（1.0）。
   没写时缓冲里残留的取值 1 不被采用。
3. 开关写 0、写 2、写 `0xFFFFFFFF`：与没写相同，原值照实带出，原因是"开关不为 1"。
4. 开关写 1、子设备号 0 与 1：有效值 1，`VirtualModeSupport` 1，安装 DDI，放大倍率的位型 `0x40800000`（换算 4000/1000），
   缩小倍率的位型 `0x3F800000`（换算 1000/1000）。只上报第一个口（子设备号 0）与子设备号 `0x00FFFFFF` 时同样打开。
5. 开关写 1 而第二个子设备号是 `0x01000000`：按 0 处理，原因是子设备号，带出下标 1 与取值。
6. 开关写 1 而两个子设备号都不满足：带出的是第一个（下标 0，`0x80000000`）。
7. 开关写 0 而子设备号不满足：原因是开关，不是子设备号。
8. 开关写 1 而显示 DDI 没挂、子设备数为 0、子设备表为空指针：都按 0 处理，原因各不相同。
9. 输出为空指针：函数返回 0。

### `DSP-MPO-PSCL post composition fold`

覆盖的用例：

1. 一项能否折算：三组 SDK 示例与 1.5、2、4 倍可以折算，倍率按 1/1000 给出（拉伸示例横 1875、竖 1406）；4.01 倍拒
   （放大超过报的 4.0，取值 4010）；缩小拒（取值 666）；翻转位 1、2、3 拒；旋转 0 按不旋转放行，2～5 拒；
   源矩形或目标矩形为空拒；目标矩形越出模式拒，本源未提交模式时不比；入参或出参为空。
2. 坐标映射：S 映到 T；平面 (100,100)-(300,200) 在拉伸示例下是 (187,140)-(562,281)；两个相邻平面的公共边都映到第 960 列；
   居中示例只平移；负坐标向下取整（-1 映到 -2）；平面越出 S 时不折算、原样拷贝。
3. 开发板实测的那一次核对（没有合成后参数）：照旧按层 0 的整幅规则拒（字段 `SrcRect.right`，取值 1280）；
   同一请求带恒等的合成后参数时结论相同，不折算。
4. 同一桌面按合成后参数给出（S = 1280×720、平面 0 在 S 里 1:1）：`PostFlip` 为 1 时放行；为 0 时整次拒绝，
   字段 `pPostComposition`、取值 1500；拉伸质量 2（开发板的取值）与 0 在折算后都是缩放，拒；AFBC 源宽 1000 拒；
   线性分配越界拒；Cluster 与 Esmart 桌面 4 倍都放行；合成后参数带翻转与 4.01 倍时在逐平面之前拒。
5. 叠加平面：自身 2 倍、合成后 4 倍，合并 8 倍在 ESMART0 上放行、在 CLUSTER3 上拒（取值 8000，拒绝带出折算后的目标矩形）；
   平面越出 S 拒；居中示例加 2 倍叠加放行；平面全关着时按关平面处理。
6. 分组核对：合成后参数只交给所属的组；`PostFlip` 为 0 时报那一组的源与整次调用的平面序号；去掉合成后参数时照旧拒。

## 开发板判据

改开关之后用软件重启 GPU 设备，不插拔线缆：

```
pnputil /restart-device "ACPI\RKCP3005\0"
```

切换分辨率时显示器会重新同步，画面短暂变黑。

1. 开关不写（缺省）：
   - 内核日志有 `disp: PostComp 0 (default), effective 0 (the switch is not 1): VirtualModeSupport 0 …, DxgkDdiGetPostCompositionCaps not hooked, post composition MaxStretchFactor 1000/1000, MaxShrinkFactor 1000/1000`。
   - 内核日志没有 `disp.mpo: post composition caps` 行。
   - 第 3 版翻页的原始参数行照旧是 `post composition none`。
2. 写 `PostComp` = 1，重启 GPU 设备：
   - 适配器启动成功，内核日志没有 `0xC0000059`。
   - 内核日志有 `disp: PostComp 1 (registry), effective 1 (on): VirtualModeSupport 1 …, DxgkDdiGetPostCompositionCaps hooked, post composition MaxStretchFactor 4000/1000, MaxShrinkFactor 1000/1000; 2 video output child(ren) checked`。
   - 下列各项取证并记录，不作通过条件：
     - 设置页的分辨率列表与开关为 0 时相比多了哪些；
     - 切换到 1280×720 时是否换时序（内核日志里有没有换模式的步骤）；
     - 核对一侧的 `raw post composition` 行与翻页原始参数行里合成后参数的四项取值；
     - 平面 0 分配的宽高；
     - 光标的位置与大小；
     - 第二个口开着时，复制是否改用 DWM 复制；
     - `disp.mpo: post composition caps` 行的次数与报出的倍率。
3. 删去开关，重启 GPU 设备：回到第 1 条的状态。
4. 三条的内核日志都没有 `E` 级别的行、页错误与超时恢复。

### 虚拟模式取证

让源进入虚拟模式（桌面 1280×720，VidPn 源模式与时序仍是 1920×1080），取系统在虚拟模式下实际交来的合成后参数。
做法与依据见 [dxgkrnl 的虚拟模式与合成后参数](../../../external/dxgkrnl/virtual-mode.md)的"进入虚拟模式的途径"。
前提：接 1920×1080 的 HDMI 显示器；`tools/board/display-mode.ps1` 拷到开发板 `C:\rock5t\tmp\display-mode.ps1`。
改桌面分辨率时桌面整体放大一次，不闪烁。

1. 写开关，重启 GPU 设备：

   ```
   reg add HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v PostComp /t REG_DWORD /d 1 /f
   pnputil /restart-device "ACPI\RKCP3005\0"
   ```

   - 正常：内核日志有 `disp: PostComp 1 (registry), effective 1 (on)` 一行。
   - `display-mode.ps1 -Query` 的 `desktop image now` 段里，HDMI 那条路径是 `supportVirtualMode=yes`，带 `pathSourceSize=1920x1080`。
     是 `no` 时声明没有传到系统，停在这一步，取回启动日志。
2. 切到虚拟模式：

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Desktop 1280x720
   ```

   - 正常：`RESULT` 行 `desktop=1280x720 source=1920x1080 target=1920x1080@60 … failed=no`；`desktop image after` 段是 `sourceMode(desktop)=1280x720`、`pathSourceSize=1920x1080`。
   - `failed=yes`：脚本已写出 `desktop supply` 行（交给系统的取值）与 `SetDisplayConfig` 的返回码，原样记录，跳到第 4 步。
   - 等画面稳定后取一张 Linkr 截图：桌面应铺满显示器。
3. 取回内核日志，记录下列各行：
   - 没有换时序：这一步之后没有新的 `disp.vidpn: commit:` 行，或提交行仍是源 1920×1080、目标 1920×1080；`disp.mode:` 没有换模式的步骤。
   - 核对一侧：`disp.mpo: check source 0 raw post composition #…` 行的 `SrcRect`、`DstRect`、`Flags`、`Rotation`，以及括号里是 `identity, accepted` 还是 `not identity, judged by folding it into the planes of this source`；
     后者另有一行 `disp.mpo: check source 0 rejected` 带 `post composition src … dst … folded into the planes`，记下字段、取值与原因。
   - 翻页一侧：`disp.mpo: flip3 source 0 raw #…` 行末的 `post composition` 取值（翻转位、源矩形、目标矩形、旋转四项）。
     限次的原始参数行在第 1 步重启 GPU 设备时已经写完；本源翻页带的合成后参数一变就另写一条，括号里带
     `post composition change <k> of at most 64`。这一步没有这样的行，就是翻页一直没带合成后参数（`none`）。
   - 核对的拒绝行：`disp.mpo: check source 0 rejected` 的平面、窗口、字段与取值。
   - 平面 0 分配的宽高：取 `flip3 … plane 0:` 行的 `alloc` 句柄，找同一句柄的 `surf alloc <句柄> … created: <宽>x<高>` 行。
   - `disp.mpo: post composition caps` 行的次数。
4. 回到桌面等于源模式：

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Desktop off
   ```

   - 正常：`RESULT` 行 `desktop=1920x1080 source=1920x1080 … failed=no`。
5. 删去开关，重启 GPU 设备，再切一次：

   ```
   reg delete HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters /v PostComp /f
   pnputil /restart-device "ACPI\RKCP3005\0"
   pwsh -NoProfile -File C:\rock5t\tmp\display-mode.ps1 -Desktop 1280x720
   ```

   - 记录系统的回答：`desktop image before` 段（路径是否报支持虚拟模式、有没有桌面图像信息），以及脚本交给系统时各次 `SetDisplayConfig` 的返回码与 `RESULT` 行的 `desktop=` `source=` `target=`。
   - 路径不报支持虚拟模式时，查询结果里源模式的索引无效（`index 131071`），脚本写 `ERROR: desktop: path[0] has no usable mode in the query`，不调用 `SetDisplayConfig`，以 `failed=yes` 结束。这一结果就是系统的回答。
   - 桌面变成 1280×720 时，用 `display-mode.ps1 -Width 1920 -Height 1080 -Hz 60` 改回。
6. 各步的内核日志都没有 `E` 级别的行、页错误与超时恢复。

### 折算的取证

单屏虚拟模式下系统没有给合成后参数（验证记录第三行），折算的翻页、光标与复制三部分还缺系统实际给的取值。
下面三项各取一次，只记录、不作通过条件。前提与上一节相同（开关 `PostComp` = 1，`display-mode.ps1` 已拷到开发板）；
只用第二个口（HDMI_2）即可做第 1、2 项。

1. 带叠加平面的虚拟模式：`display-mode.ps1 -Desktop 1280x720` 之后运行
   `d3d11probe -mpo -display <第二个口的显示器序号> -seconds 6 -hold 20`。
   画面：固定深灰底的无边框窗口，正中一个 48×48 的青绿方块，移动段约 220 像素/秒水平平移，没有整屏换色。
   记录：`raw post composition` 行（有没有、四项取值）；`check source … rejected` 行的字段、取值与原因；
   `flip3 source … raw #… (…, post composition change …)` 行的取值；`d3d11probe` 末尾的 `composed`、`overlay` 计数。
2. 虚拟模式下的光标：第 1 项结束后 `display-mode.ps1 -CursorTo 640,360`。记录 `disp.cursor:` 的
   `cursor window on at (…) …x… from (…) …x…` 一行，以及 Linkr 截图里光标尖端是否在桌面 (640,360) 处（屏上约 (960,540)）。
   系统没有合成后缩放时由内核缩放光标的形状与位置（见 dxgkrnl 文档的"合成后参数：光标"），这一项看的是内核给的取值。
3. DWM 复制两个口分辨率不同：要两个口都接上显示器，第一个口（HDMI_1）热插拔恢复之后再做。
   `display-topo.ps1 -Mode clone -KeepTargetModes`，记录两个源各自的 `raw post composition` 行与 `desktop image` 段。
4. 收尾：`display-mode.ps1 -Desktop off`，删去开关，重启 GPU 设备。

## 判据汇总

本表列出本模块的源码范围与本机单测（`L2`）：`L2` 可直接在本机运行表中命令。

`源码` 行只列本模块的纯函数与 DDI 本体所在的两个文件：开关、折算判定与坐标映射在 `driver/dispout_mpo_calc.c`，能力查询、合成后参数的取出与原始参数行在 `driver/dispout_mpo.c`。这两个文件同时含[多平面翻页](../plane-flip/README.md)、[图层池](../layer-pool/README.md)与 [YUV 平面](../yuv-planes/README.md)的实现，几个模块的改动互相让对方的读数变旧，这一层无法再细分。加载时读开关的 `driver/dispout_core.c`、类型 16 应答所在的 `driver/qai.c` 与挂 DDI 的 `driver/ddi.c` 只有本模块的调用点，`test/hosttest_mpo.c` 是单测，都不写进来。

同目录没有 `board-checks.psd1`："开发板判据"、"虚拟模式取证"与"折算的取证"三节还没有写成切片，本表只有主机单测一项（`hosttest_mpo` 的 `DSP-MPO-PSCL post composition switch` 与 `DSP-MPO-PSCL post composition fold` 两组）。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/dispout_mpo_calc.c`、`gpu-win:driver/dispout_mpo.c` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-disp.ps1` | `^SELFTEST-DISP: PASS$` |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-14 | 30.0.1114.2250 | 通过：开关不写、写 1、删去三种状态的启动日志与第 1、2 条相符，写 1 时适配器启动成功、没有 `0xC0000059`；三条的内核日志没有 `E` 级别的行、页错误与超时恢复。取证：模式列表 24 项不变；切换到 1280×720 不换时序，系统采用路径缩放（源 1280×720、时序 1920×1080），不进虚拟模式，翻页与核对里没有非恒等的合成后参数；平面 0 按 1280×720 分配；能力查询启动时 5 次、每次切换 8～9 次。重启 GPU 设备之后系统没有给光标形状，光标窗口一直关着；第二个口的显示器关着。光标与复制两项未取到 |
| 2026-11-15 | 30.0.1114.2348 | 虚拟模式取证第 1～6 步通过：开关为 1 时路径报 `supportVirtualMode=yes`；`-Desktop 1280x720` 的 `RESULT` 是 `desktop=1280x720 source=1920x1080 target=1920x1080@60 … failed=no`，没有换模式的提交，Linkr 截图是 1280×720 的桌面铺满显示器；`-Desktop off` 回到 1920×1080；删去开关后路径报 `supportVirtualMode=no`，查询里没有桌面图像信息，脚本未交给系统。取到的取值：dwm 的共享主表面 1920×1080（格式 21）；核对拒绝一次，`plane 0 layer 0 window CLUSTER2, field allocation width, value 1920 (0x00000780); the afbc plane must scan the whole allocation`；核对一侧的合成后参数原始行与翻页原始参数行都没有出现；合成后能力查询每次切换 3 次。各步内核日志没有 `E` 级别的行、页错误与超时恢复 |
| 2026-11-15 | 30.0.1115.126 | AFBC 按源矩形裁剪扫描后再取证（第 1～4 步）：不写开关时正常桌面截图正常、没有 AFBC 拒绝行；开关为 1、`-Desktop 1280x720` 成功，"AFBC 平面必须整幅扫"的拒绝不再出现，Linkr 截图桌面铺满、不错位；核对拒绝一次，`plane 0 layer 0 window CLUSTER2, field StretchQuality, value 2 (0x00000002); src 1280x720 dst 1920x1080; src 0,0,1280,720 dst 0,0,1920,1080 alloc 1920x1080 layout 1`；核对一侧的合成后参数原始行与翻页原始参数行都没有出现；共享主表面 1920×1080（格式 21）。`-Desktop off` 与删去开关后正常。各步内核日志没有 `E` 级别的行、页错误与超时恢复 |
