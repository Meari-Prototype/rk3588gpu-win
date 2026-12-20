# 立体 3D 的测试

## 主机单测

| 测试 | 真实覆盖 |
|---|---|
| `test/hosttest_s3d.c` | HDMI VSDB 手工样本 A～F 与真实 EDID 样本、`3D_Present/Multi/Mandatory/FpSvdMask/Reason`、必备格式、SVD 与逐条列表、链路上限、帧封装时序、3D/2D VSI 内容字、右视图偏移与表面核对、五种扫描窗口结论 |
| `test/edid_test.c` | 注入用 Pixio 变体：CTA 校验和、第一条带 `HDMI_Video_Present` 的 VSDB、必备派生只落在模式表已有的 720p60/VIC4、重复模式 `Fp3d` 或合并、链路上限过滤、`Stereo3d` 汇总；真实 Linkr/Pixio/CTEST 输入均核对 `Stereo3d = 0` |
| `test/hosttest_disp.c` D118 | 五种源类型 × `Fp3d` 两值 × 尺寸相等/不等 × 逐行/隔行的 40 格矩阵；拒绝优先级固定为源类型 → 目标无帧封装能力 → 隔行 → 尺寸。未 pin 源的类型/尺寸 0 是正常候选；pin 立体源在 DP 目标上即使目标未 pin 也拒绝，在 HDMI 目标未 pin 时仍可协商；普通图形不受立体门禁；提交只收 `GRAPHICS`/`GRAPHICS_STEREO`，不收 `ADVANCED_SCAN` |
| `test/hosttest_disp.c` 帧封装时钟 | `RkgDispCalcFpOutClockKhz(74250, stereo=1, fp3d=1, progressive=0)` 得 148500；去掉立体、去掉 `Fp3d` 或改成隔行都不翻倍；输入 0 或乘法溢出回 0，预检原因 `frame packing output timing overflow` |
| `test/hosttest_disp.c` stereo flip writes | 用真实池布局钉右窗写表：端口 0 桌面 ESMART2、第一叠加 CLUSTER3；端口 1 Cluster 桌面布局第一叠加 ESMART0。右窗 MST = 分配基址 + `RightOffset`，`DSP_ST = (0, RightLine)`，`DSP_INFO` 仍是一个视图的宽高；立体源上的单视图内容两窗都扫左视图 |
| `test/hosttest_disp.c` 链路能力 | 真实 Pixio/Linkr/CTEST EDID 都没有 3D 声明，`Capabilities.Stereo` 不置位；链路能力其余位不受立体开关影响 |
| `StereoPrimary_test.cpp`（mesa UMD） | 形状与线性扫描格式、右视图偏移与分配大小、56 字节 `RKG_SURF_PRIV` 生产填法、打开方核对、Present/Blt 标志映射、子资源编号与轮换层数；同一组布局输入还调用内核纯函数 `RkgS3dSurfCheck` 交叉复核 |

这些主机测试不访问硬件；运行方式仍按仓库通用自测脚本。它们钉的是纯函数与写入清单，不代替开发板上的 HDMI/VOP 观察。

## 开发板探针

`d3d11probe -stereo` 自成一轮且与其它模式互斥：

- `windowed_enabled` 打 `IDXGIFactory2::IsWindowedStereoEnabled`；
- `modes` 对每个输出口打 `GetDisplayModeList1(B8G8R8A8_UNORM, DXGI_ENUM_MODES_STEREO)` 的条数、`stereo=` 条数与前 8 条；
- `modes_disabled` 对同一口加 `DXGI_ENUM_MODES_DISABLED_STEREO` 再取一次，打条数与 `stereo=` 条数。系统立体开关为 0 时 DXGI 只在带这一位时列出立体模式（[platform.md](platform.md#系统开放立体模式的条件)）；
- `kmt` 对同一口按设备名经 `D3DKMTOpenAdapterFromGdiDisplayName` 取 VidPN 源号，打 `D3DKMTGetDisplayModeList` 的条数、`Flags.Stereo` 为 1 的条数与 `IDXGIOutput6::GetDesc1` 的 `ColorSpace`，`hdr=1` 表示色彩空间是 `DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020`。行格式：`D11P-STEREO kmt output=<n> device="<名>" source=<源，打开适配器失败时为 -> open=0x<状态> list=0x<状态> count=<n> stereo=<n> colorspace=<值> hdr=<0|1>`。这两行只记录、不判；
- `array_share` 建 64×64 两层数组纹理（`MISC_SHARED|SHARED_NTHANDLE`）并让子进程 `OpenSharedResource1`，只记录三个 HRESULT；
- `-fullscreen` 在第一个有立体模式的输出口建覆盖它的无边框窗口，直接建全屏立体交换链，左层深灰 `(0.15,0.15,0.15)`、右层深青 `(0.10,0.25,0.25)`，静止呈现 120 帧。创建失败是 `SKIP reason=create_failed`，不计 pass/fail；没有立体模式是 `SKIP reason=no_stereo_modes`。

探针输出与判据表见 [graphics-probes](../../../testing/board/graphics-probes/README.md#-stereo)。

电脑上的读数（x64、NVIDIA GeForce RTX 4070 SUPER，显示器没有 3D 声明，`-stereo -luid 0:0x1400c`）：`windowed_enabled value=0`；`modes … count=277 stereo=0`；`modes_disabled … count=277 stereo=0`；`kmt … source=0 open=0x00000000 list=0x00000000 count=9792 stereo=0 colorspace=0 hdr=0`；`RESULT pass=5 fail=0 exit=0`。这组读数只说明三行在别的驱动上能取到值；没有 3D 显示器时三层都没有立体模式。

## 开发板判据

注入 EDID 的身份必须先核对，不能只写“同一块 384 字节 EDID”：测试样本是 Pixio PX27U Wave，PNP ID `PXO`、产品码 `0x2700`（设备实例里表现为 `DISPLAY\PXO2700`）、监视器名字符串 `PX27U Wave`。注入变体只把 HDMI VSDB 换成 `3D_Present = 1` 的样本并修正扩展块校验和；分辨率表不新增。原 Pixio EDID 没有 1080p24 与 720p50，派生规则只给模式表已有模式置 `Fp3d`，实际只有 720p60/VIC4 一条。

### 未注入基线

1. 确认 `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters\EdidTestPort1` 不存在，重启 GPU 设备或整机，让端口 1 读真实 Pixio EDID。
2. 端口 1 的 EDID 3D 行是 `present 0 multi 0, frame packing modes 0 ()`；本次枚举没有 `stereo source modes` 行；`UpdateMonitorLinkInfo` 的日志中目标 1 是 `stereo no (stereo3d 0)`，能力值 bit0 不置位。
3. `d3d11probe -stereo` 在端口 1 对应输出上没有 `stereo=1` 模式；带 `-fullscreen` 时按 `SKIP reason=no_stereo_modes` 记录。用现装包作对照运行同一探针，未注入的被测包与对照都不能报出立体模式。
4. 这一段新增日志没有 `E` 级行；尤其没有 stereo、VSI、右窗借用或帧封装溢出错误。

### 注入生效

1. 把注入变体写入 `EdidTestPort1`（`REG_BINARY`），按热插拔测试开关的方法让端口 1 重读 EDID。先认替换行：`EdidTestPort1 replaced target 1's edid: 384 byte(s) from the registry, vendor PXO, product 0x2700 …`。
2. 端口 1 随后写 `present 1 multi 0, frame packing modes 1 (1280x720@60)`；端口 0 的真实 EDID 不受替换影响。
3. 重新枚举后，目标 1 的路径有 `stereo source modes <n> for target 1` 且 `<n>` 非 0；`UpdateMonitorLinkInfo` 写 `stereo yes (stereo3d 1)`，能力值 bit0 置位。DP 目标仍不报 Stereo。
4. 驱动一侧：内核日志有 `enum: path <源>->1 stereo source modes <n> (target not pinned)` 且 `<n>` 非 0；`d3d11probe -stereo` 在对应输出口的 `kmt` 行 `stereo` 非 0 且 `hdr=0`。这两项是本驱动能保证的部分。
5. 系统一侧按 [platform.md](platform.md#对开发板读数的判定) 判定：`modes` 行 `stereo=` 非 0 要求系统立体开关为 1；开关为 0 时 `modes` 行 `stereo=0` 而 `modes_disabled` 行非 0，记"系统未开放立体"，不记驱动失败。`kmt` 行 `hdr=1` 时先关闭该显示器的 HDR 再取。`windowed_enabled` 同样取决于系统开关，不能只由本驱动保证。
6. 这一段新增日志同样没有 `E` 级行。

### 进入立体

1. 让系统进入报告的立体模式后，`disp.mode` 写 `port <p> frame packing 1280x720@60: clock 148500 khz, vtotal 1500, right view at line 750`。二维 720p60 是 74250 kHz、`VTotal = 750`；这里的 148500/1500/750 都是帧封装后的输出值。
2. VP 纵向时序按同一帧封装模式写：`VTOTAL_VS_END = 0x05DC0005`（1500 总行、5 行场同步），`VACT_ST_END = 0x001905D7`（有效区从第 25 行到第 1495 行结束值）。横向寄存器不因立体改变。
3. HDMI 口写 3D VSI 并读回 `contents 0x00050181 0x000C032a 0x00000040`（对应字节 `81 01 05 2A 03 0C 00 40 00`），状态行走向 `off -> 3d frame packing`。
4. 两个 HDMI 口分别核右窗借用：端口 0 第一叠加窗口是 CLUSTER3；端口 1 缺省布局第一叠加窗口是 CLUSTER1，Cluster 桌面布局下第一叠加窗口是 ESMART0。右窗目标矩形从 `(0, RightLine)` 开始，两个窗口同一写组生效；不能出现只换左半或只换右半的画面。
5. 立体期间 MPO 能力对本源回 0 个平面、硬件光标形状入口回 `STATUS_UNSUCCESSFUL`；两者第一次各写原因行。
6. 带 `-fullscreen` 且交换链建成时，120 帧期间画面静止：裸眼看是一块暗色；快门眼镜下左眼见深灰、右眼见深青。创建失败按 `SKIP reason=create_failed` 记录，不把系统未进入立体误判成驱动失败。

### 退出、关闭与恢复基线

1. 先切回非立体模式且保持显示器点亮：HDMI 口写 2D 尾随帧并读回 `contents 0x00040181 0x000C036b 0x00000000`，状态行走向 `3d frame packing -> 2d trailer`；非立体 HDMI VIC 厂商信息帧仍不出现。离开立体后的第一次 MPO 能力/光标形状查询写恢复行。
2. 删除 `EdidTestPort1`，再重启 GPU 设备或整机。关停路径要写 `vsi off`：`state 2d trailer -> off`。若读回确认 `VSI_TX_EN` 仍置位，状态保持且这次恢复判据不通过；若只是控制器时钟已关导致跳过，也必须如实记录为未确认关闭，不能写成 `off`。
3. 重启后端口 1 读回真实 Pixio EDID：EDID 3D 行恢复 `present 0 multi 0, frame packing modes 0 ()`；不再出现新的 `stereo source modes` 行；`UpdateMonitorLinkInfo` 恢复 `stereo no (stereo3d 0)`；探针不再列出 `stereo=1` 模式。
4. 完整闭环的状态链是 `off -> 3d frame packing -> 2d trailer -> off`；三段转换都要有读回确认。任何 `UNKNOWN`、访问拒绝、`E` 级行或缺少最后一级 `off` 都要写入验证记录，不能把该次验证记为通过。

## 开发板验证记录

| 日期 | 板卡/显示器 | EDID 输入 | `-stereo` 结果 | 内核日志核对 | 结论 |
|---|---|---|---|---|---|
| 2026-11-29 | ROCK 5T，Linkr（第二个口），驱动包 30.0.1129.801 | `EdidTestPort1` 注入 384 字节 EDID（`PXO`，`0x2700`），`frame packing modes 1 (1280x720@60)` | `RESULT pass=5 fail=0 exit=0 fl=11_1`；KMT 一层 `stereo=8`；DXGI 一层 `stereo=0`（系统立体开关为 0） | `source 0 stereo source modes 2 for target 1`；`link info: target 1 … stereo yes`；删除 `EdidTestPort1` 后 `stereo no`，E 行 0 | 通过 |
