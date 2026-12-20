# 硬件光标测试

本文件列硬件光标的主机单测、开发板判据与验证记录。

## 主机单测

在仓库根目录运行：

```pwsh
pwsh -NoProfile -File test\run-disp.ps1
```

结果须为 `RESULT: PASS`、`SELFTEST-DISP: PASS`，且 `hosttest_disp` 为 0 FAIL。

- `DSP-SCAN-CURS cursor layer`：输入开发板上两种槽布局（状态 A、状态 B）与共享寄存器原值，核对两个口同一个绑定计划
  （`RkgDispCalcCursorPlan`）：状态 A 下两个口 × 四个桌面窗口逐格、光标不在最上面的槽、在别的 VP 的槽里、port mux 编码
  不合格、桌面窗口不在本口的槽、层序要改（加槽、port mux 加 1、归属写回本 VP）与没有可加的槽；128 组输入的不变量（光标在
  最上面的槽、归属、混合器偏移、层序变化标志）；port mux 改了之后 pre-scan 按 `bg_dly` 之差改写（板上 1080p 的
  `0x03F3002C`）；改层序前要等的别的 VP（`RkgDispCalcOvlWaitVps`：开发板实测的提交位 `0x0` 不等，VP2 不出帧时它挂着的
  bit2 不等、出帧时等，本 VP 与 VP3 以上的位不算）；混合器编号、11 笔窗口写、快照项；绑定与撤回在假寄存器上的结果（撤回写回绑定前读出的 Alpha 与读通道号，
  层序、预扫描与 `bg_dly` 不动）。读回比对覆盖 `REGION0_CTRL` 写两笔只比最终值、四个 Alpha 不一致与同一寄存器写三笔
  （`test/disp/test_cursor.c` 的 `TestCursorLayer`、`D41Mixer`、`D41Readback`）。
- `DSP-SCAN-CURS cursor shape`：覆盖三种指针形状、保留标志、单色反色、彩色预乘与图外透明（`TestCursorShape`）。
- `DSP-SCAN-CURS cursor place`：覆盖屏内、四边越界、贴边、720p、屏外与整数边界；位置更新、关窗口与重绑写表使用开发板上
  缓冲地址 `0xE6C10000` 起的槽（`TestCursorPlace`）。
- `DSP-SCAN-CURS cursor iova`：`vop_mmu` 就绪后光标缓冲改用自管区（`vop_mmu` 承载可上屏缓冲）。槽 3 的 IOVA `0x0040C000`
  （目录项 `0x1`、页表下标 `0xC`，报告第 6.2 节 T8 段）、四个槽依次 16 KiB；映射状态的基址必须是区间起点，
  越出区间的基址、槽号 4、空输出与基址 0 拒绝。未就绪时光圈不可用，硬件光标不开；跨 4 GiB 的仍拒绝。裁剪偏移
  `SrcY × 256 + SrcX × 4` 不变：同一放置在物理地址上写 `0xE6C15428`（板上值），在槽 3 的 IOVA 上写
  `0x0040D428`。两口 3D 表缓冲的自管 IOVA `0x00410000` / `0x00420000`，端口越界不写（`TestCursorIova`）。
- `DSP-SCAN-CURS cursor after restore`：覆盖失败写回、定时重写回与停止设备后的处置，以及第二个口绑着 ESMART0 时的重绑
  （`TestCursorAfterRestore`）。
- `DSP-SCAN-CURS cursor gate`：覆盖窗口"该不该开"判定（`RkgDispCalcCursorGate`）的 128 格全组合、逐条关掉一个输入的原因与
  非 0 未定值；源核对与放置用真实函数现算，输入板上 20261103-swap1 一轮实测的对调前后、复制、隐藏、
  换模式期间重装形状与旧窗口两档，含"别的源的形状被拒抹掉已装形状"这一格（`TestCursorGate`）。
- `DSP-SCAN-CURS` 另覆盖源到口的判定（`RkgDispCalcCursorPorts`）：单口、扩展、复制、接着的口里有一个没有可用的图层、
  没有口接着的源、越界的源号、旋转与判定顺序；目标 2（DP）没有光标图层：复制到目标 2 的三种拓扑
  （0->0+0->1+0->2、0->0+0->2、0->1+0->2）与只接目标 2 的源都回 `REJ_UNBOUND`，目标 2 的像素来自另一个源时 HDMI 口仍然收下形状；
  新形状的槽（`RkgDispCalcCursorFreeSlot`）与每个口的光标窗口。`DSP-SCAN-CURS` 另有一格：复制到目标 2 时 HDMI 口的窗口报
  `no usable layer`，目标 2 的像素来自另一个源时窗口仍然打开。
- `DSP-SCAN-CURS cursor two ports`：按桌面几何的放置（1:1、居中、放大 2 倍、缩小到 2/3 与 1/3、贴边、凑偶与隔行取）；
  第二个口 ESMART1 的窗口写表（5 笔、带缩放的 7 笔、缩放之后回到 1:1 的 7 笔、绑定的 11 笔）；第二个口在板上
  状态 A 下的绑定计划（与第一个口同一个函数，其余用例在 DSP-SCAN-CURS）
  （`TestCursorTwoPorts`）。
- `DSP-MON-MPWR power events` 核对光标的事件按口判：本口关着时跳过本口的写入。
- `hosttest_mpo` 的 `DSP-MPO-POOL pool`、`DSP-MPO-CHECK defaults` 核对光标开着时图层池不报两个口的光标窗口。
- `DSP-HDMI-P0SW stop order` 核对停止设备先解绑光标（`TestStopOrder`、`test/disp/test_path.c`）。

`DSP-SCAN-CURS switches + cursor read ids` 覆盖本模块的开关、AXI 读通道号与线路格式转换位并进窗口写表：

- `HwCursor`、`FirstPortModeset` 未设时都取缺省 1；注册表显式设 0 得 0，设 1 得 1
  （`TestDisplaySwitchAndCursorReadId`）。
- 读通道号并进窗口写表（`RkgDispCalcWinTableIds`）：开发板上 ESMART3 的 `CTRL1` 原值 `0x0000D0C0`，按表并入
  `0x0A`/`0x0B` 后须为 `0x0000B0A0`，`CTRL1` 掩码 `0x8001F1F0`，其它 10 笔不动；ESMART1 的绑定表并入 `0x0C`/`0x01`；
  没有 `CTRL1` 一笔的位置更新表、空表与 Cluster 窗口不并入。撤回只恢复 `[8:4]`、`[16:12]`，YMIRROR 与其它位保持
  现值。开发板实测撤回写回 `0x0000D0C0`。
- 转换位并进窗口写表（`RkgDispCalcWinTableYuv`）：ESMART3 的 YCbCr 4:4:4 BT.709 与 RGB；CLUSTER2 两笔 `WIN_CTRL0` 时并进
  最后一笔（YCbCr 4:2:2 BT.2020 与 RGB）；没有这一笔、空表与不存在的窗口不并入。
- `hosttest_mpo` 的 `DSP-MPO-POOL enable` 核对开着的窗口现在用着的号的取法（`RkgDispCalcMpoWinLiveIds`：ESMART2 固件值 `0xD0C0`、
  CLUSTER2 的 `0x62` 与合成的 `0x16A`），以及按它判同总线重号（`RkgDispCalcMpoPoolOpen`）。

## 开发板判据

先完成旧路径安装与回归，再完成新路径回归；两者都须 0 失败。以下步骤针对新路径。

1. 删除 `HwCursor` 与 `FirstPortModeset`，重启 GPU 设备。
   结果：日志分别写出 `HwCursor 1 (default)` 与 `FirstPortModeset 1 (default)`。绑定行包含
   `esmart3 ctrl1 @0x1e04 0x0000d0c0 -> 0x0000b0a0`，读回为 `0 mismatch(es)`。
2. 经 Linkr 把指针移进第一个口，再移动数次。
   结果：截图中光标可见并跟随移动，桌面不黑。四角、边缘与文本框上的软件光标回归仍须符合原有判据。
3. 把第一个口换到 1280×720，再换回 1920×1080。
   结果：两次换模式后光标仍正常，重绑读回一致。
4. 设 `HwCursor` = 0，重启 GPU 设备。
   结果：撤回行包含 `esmart3 ctrl1 … 0x0000b0a0 -> 0x0000d0c0`，读回为 `0x0000d0c0`。系统使用软件光标，
   画面正常。
5. 若 ESMART2 的通道与 `0x0A`/`0x0B` 重叠，检查拒绝日志。
   结果：日志写出 ESMART2 `CTRL1` 的偏移、整字、YRGB 与 UV 字段值，不绑定光标，不写新的绑定表。

第二个口与复制模式的判据（两个口都接显示器）：

6. 扩展模式，重启 GPU 设备。
   结果：第二个口的桌面窗口绑上之后有 `cursor bind (port 1): … plan ok: esmart1 slot 3, mixer 2 at 0x670`、
   `0 mismatch(es)` 与 `cursor layer bound: esmart1 on port 1`，第二个口的桌面不黑、不花。
7. 把指针移进第二台显示器并移动数次，再移回第一台。
   结果：日志有 `port 1 cursor window on at …`，截图中第二台的指针处有光标并跟随移动；移回第一台后有
   `port 1 cursor window off` 与 `port 0 cursor window on`，两台之间来回时任何一台都不出现两个光标或没有光标。
8. 切到复制模式，移动指针。
   结果：两个口各有 `cursor window on`，两台显示器的光标位置与桌面内容对得上；分辨率与桌面不同的那一台上
   光标按桌面的比例缩放，`cursor window on` 行里显示的尺寸与取的尺寸不同。
9. 第二个口换模式、拔掉再接上、关显示器再唤醒各一次。
   结果：每次之后有新的 `cursor layer bound: esmart1 on port 1` 与 `port 1 cursor layer bound: window written …`，
   光标仍然显示。
10. 设 `HwCursor` = 0，重启 GPU 设备。
    结果：没有 `cursor bind (port 1)` 行，两个口都用软件光标，第二个口的叠加平面数回到光标关着时的值。

驱动侧 MMIO、加锁与系统是否改画软件光标不能由纯函数单测覆盖，必须按上述开发板判据验证。

用脚本代替第 2 步移动指针时（会话 1 调 `SetCursorPos`），先用 `GetCursorInfo` 读 `flags`。最近一次输入不是鼠标时，系统隐藏指针，`flags` 为 2（`CURSOR_SUPPRESSED`），驱动日志写 `visible 0` 并关掉光标窗口，这是正确行为，不是故障。`SetCursorPos` 不会取消隐藏；在会话 1 用 `mouse_event` 注入一次相对移动后 `flags` 回到 1，再测。

## 验证记录

节名已由旧组号改为文档号；下表的结果行按现节名改写，日期与计数未动。

| 日期 | 驱动包或范围 | 结论 |
|---|---|---|
| 2026-10-24 | 诊断包 `0.0.1024.1849` | ESMART3 从 `0x0000D0C0` 改成 `0x0000B0A0` 后光标正常显示并跟随移动，桌面不黑；撤回写回 `0x0000D0C0`。这是诊断写法的开发板证据，不是主线缺省打开的验证 |
| 2026-10-24 | 当前改动的主机单测 | `hosttest_disp` 为 `1182 ok, 0 FAIL`；新增组为 `10 passed, 0 failed` |
| 2026-10-24 | 驱动包 `0.0.1024.1945` | 标准构建为 `SELFTEST: PASS`；WDDM、MCDM 与显示驱动均为 0 errors、0 warnings |
| 2026-10-24 | 驱动包 `0.0.1024.2000`（主线，两个开关不设） | 两条路径回归 0 失败。日志写出 `HwCursor 1 (default)`，绑定时 `esmart3 ctrl1 @0x1e04 0x0000d0c0 -> 0x0000b0a0`，读回 0 处不一致。第一个口在 1080p、720p、切回 1080p 下各挪 5 次，光标都正常、跟随移动，桌面不黑；重启 GPU 设备后重新绑定。设 `HwCursor` = 0 后撤回写回 `0x0000d0c0`，系统改用软件光标。停止前计数 `shape 36 (taken 18 ...), position 101 (33 with register writes)` |
| 2026-11-03 | 驱动包 `0.0.1103.8` | 对调线缆后用源 0 驱动第一个口：位置行一直报 `source 0 … visible 1` 而窗口不开（`window off …, 0 write(s)`）。原因是源 1 的形状被拒（`RkgDispCalcCursorSource` 返回 `REJ_SOURCE`）时，已装的形状被一起清掉并关窗口；对调本身不丢对应——源 0 的形状仍被收下，源核对用的 `Tgt[0].Feed` 为 0。窗口由所属源的位置行按现值重开；修复的主机单测与标准构建见下一行 |
| 2026-11-03 | 本改动（主机单测与标准构建） | `pwsh -NoProfile -File test\run-disp.ps1`：`DSP-AUD-PKT cursor gate 26 passed, 0 failed`（合入主线时该组改号为 `DSP-SCAN-CURS`），`hosttest_disp` 为 0 FAIL，`SELFTEST-DISP: PASS`；`tools\build.ps1`（`-DdiLevel 30`）：`SELFTEST: PASS`，wddm 与 mcdm 两变体 0 errors、0 warnings |
| 2026-11-03 | 驱动包 `0.0.1103.707`（只接第一个口，源 0 驱动） | 系统先隐藏指针（`flags=2`），驱动报 `cursor window stays off: no shape installed`；注入一次相对鼠标移动后，1920×1080、1280×720 与切回 1920×1080 下各四个位置都 `flags=1`，Linkr 截图在指针处都有光标，`window on at (460,250) 32x32` |
| 2026-11-03 | 驱动包 `0.0.1103.707`（两个口都接，平常接法：源 1 驱动第一个口） | 1920×1080、1280×720 与切回 1920×1080 下各四个位置都 `flags=1`，Linkr 截图在指针处都有光标；`window on at (460,250) 32x32`（1280×720 下为 `(300,160)`）。对调线缆的一轮未做 |
| 2026-11-03 | 驱动包 `0.0.1103.707`（对调线缆：Pixio 接第一个口） | 第一个口切 3840×2160@60，光标移到屏幕中央，日志 `cursor window on at (1920,1080) 48x48`；切回 1920×1080@60 后 `cursor window on at (960,540) 32x32`。操作者两次都在 Pixio 上看到光标。 |
| 2026-11-11 | 第二个口与复制模式的光标（主机单测与构建） | `pwsh -NoProfile -File test\run-disp.ps1`：`SELFTEST-DISP: PASS`，`hosttest_disp` 3814 条、`hosttest_mpo` 767 条，0 FAIL，其中 `DSP-SCAN-CURS cursor two ports` 31 条；驱动 wddm 与 mcdm 两个变体编译 0 errors、0 warnings，wddm 变体链接通过 |
| 2026-11-11 | 驱动包 `30.0.1111.837`（第一个口，判据 1、4、5） | 删两个开关后重启 GPU 设备：`HwCursor 1 (default)`、`FirstPortModeset 1 (default)`，`esmart3 ctrl1 @0x1e04 0x0000d0c0 -> 0x0000b0a0`，`writes and readback match`；`HwCursor` = 0 后撤回写回 `0x0000d0c0`，改用软件光标；没有遇到 ESMART2 的通道冲突。内核日志 E 0 |
| 2026-11-11 | 驱动包 `30.0.1111.907`（两台显示器扩展，平常接法：副屏由第一个口显示；判据 2、3） | 每次移动前注入一次相对鼠标移动（`flags` 2→1）。副屏 1920×1080、1280×720、切回 1920×1080 下各五个位置，Linkr 截图在指针处都有光标；1280×720 时第一个口仍输出 1920×1080，`port 0 cursor window on at (300,300) 48x48 from (0,0) 32x32 of slot 1 (source 1)`。主屏上的光标由第二个口显示：`port 1 cursor window on at (1912,1058) 64x64 from (0,0) 32x32 of slot 1 (source 0)`。内核日志 E 0，读回 0 处不一致 |
| 2026-11-12 | 驱动包 `30.0.1112.1941`（Pixio 接第二个口为主显示器，桌面 1920×1080 放大到 3840×2160；Linkr 接第一个口；判据 6～10，人看屏） | 判据 6：`cursor bind (port 1): … plan ok: esmart1 slot 3`、`cursor layer bound: esmart1 on port 1`、`port 1 pool ok: 2 plane(s)`，E 0。判据 7：移到 Linkr 时 `port 1 cursor window off`、`port 0 cursor window on at (960,540) 32x32`，移回时 `port 1 cursor window on at (1920,1080) 64x64 from (0,0) 32x32 (source 0)`。判据 8（复制）：两个口都 `cursor window on`，第二个口 64×64 在 (1912,1058)、第一个口 32×32 在 (956,529)。判据 9：换 1280×720 后 `port 1 cursor window on at (1920,1080) 96x96`；拔插与显示器断电再上电后都有重新绑定的行，指针可见，拔插时 E 行只有预期的 `port 1 link: hpd is low`。判据 10：`HwCursor` = 0 时 `HwCursor 0 (registry): no cursor layer`、`port 1 pool ok: 3 plane(s)`，没有 `cursor bind (port 1)`，软件光标正常；删去后回到 `HwCursor 1 (default)`，两个口都绑定。操作者每步回复"正常"。判据 6～10 通过 |

两个开关缺省打开、换模式后重绑与显式关闭后的撤回已按上方判据验证；AXI 读通道冲突的拒绝路径未在开发板上遇到过。
第二个口的光标在日志里按缩放后的尺寸开窗口；屏上观感、复制模式下两个口的光标与插拔后的重绑（判据 6～10）按 `30.0.1112.1941` 的记录已验证。
