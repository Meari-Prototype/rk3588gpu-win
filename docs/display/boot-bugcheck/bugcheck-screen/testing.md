# 蓝屏画面的测试

本文件写蓝屏路径的主机单测与开发板判据。

## 主机单测

命令：

```
pwsh -NoProfile -File test\run-disp.ps1
```

`test/disp/test_vop.c` 的 `TestBlueScreen` 用驱动同一份 `driver/dispout_calc.c` 编译运行，覆盖纯函数：

| 函数 | 覆盖 |
|---|---|
| `RkgDispCalcBsClip` | 正好放下、右边界裁剪、下边界裁剪、右下同时裁剪、整体在缓冲外（含起点正好在边界）、源或目的零宽高、源行距不够、目的行距不够、源比目的宽、坐标接近 `UINT_MAX`、出参为 NULL |

单测只验算术，不访问内存，不访问寄存器。

同一命令的 `TestBsPick`（`DPA-OUT-TGT-BOOT bugcheck destinations`）运行纯函数 `RkgDispCalcBsPick`，输入是每个目标的三个字段（能不能当主目的地、能不能当其余的一路、为它提供画面的源号）与系统指定的目标。四种组合各一组：只有第一个口（一路）、第一个口加第二个口（两路，目标 0 与目标 1 各当一次主目的地）、三个都点亮（三路，其余按目标号升序）、只有目标 2 点亮（一路，源 2）。另覆盖：主目的地没有路径记录时退回同号源、其余目标没有路径时不写、目标 1 接上但没点亮（主目的地接受、不当其余的一路）、目标 2 没点亮或目标 1 没接显示器时不接受、目标号 3 与空入参。

同一命令的 `TestBsBuffer`（`DSP-BOOT-BUGC blue screen buffer`）共 22 条，覆盖蓝屏缓冲，输入含开发板读数：

| 函数 | 覆盖 |
|---|---|
| `RkgDispCalcBsBufSize` | 1920×1080 与 3840×2160 一起时 33,177,600 字节、8,100 页；4096×2160 是 35,389,440 字节、8,640 页；正好 48 MiB（4096×3072）通过、多一行拒绝且写出需要的长度；开发板读数的 3840×2160（行距 15360）与 1920×1080p60 各一条；空表、个数 0、零宽高、零宽高项跳过、两个出参为 NULL |
| `RkgDispCalcBsPlan` | 主目标 1920×1080、另一口 3840×2160 → 窗口 1920×1080、行距 7680、MST `0x01000000`、`A8R8G8B8`；主目标 4K、口 1080p 时行距 15360（开发板读数）；两口都是 4K；口更高或更大时按锁存值裁；零宽高、锁存宽使行距越过 32 位、空出参 |

两个 HDMI 口取窗口几何记录的规则（`RkgDispCalcDeskGeomUse`）在 `DSP-MPO-AFBC flip afbc` 一节：读到完整记录取记录、没有记录按 1:1、正赶上改写时每帧翻页拒绝而蓝屏一支按 1:1、无法识别的结论拒绝，共 8 行；另用开发板第一个口的记录（源 1280×720 缩放到 1920×1080）核对蓝屏一支正赶上改写时按 1280×720 显示在左上角、不缩放。

同一命令的 `TestDeskEnAfterTdrBugcheck`（`desk enable after tdr, blue screen`）运行纯函数 `RkgDispCalcDeskEnPlan` 的蓝屏一支（`RKG_DISP_DESKEN_BUGCHECK`）：复位关窗标记为 `NONE`、`OLD`、`RECORDED`、`3` 与 `0xFFFFFFFF` 时都回"开窗"，标记原样、不清多平面全关标记、不由标记决定；标记 5 种 × 多平面全关 0/1 × 可见 0/1 共 20 格全组合；蓝屏一支之后标记仍是 `OLD`，可见性打开照旧不开窗；路径名 `blue screen buffer`。同一纯函数其余路径的用例在 `desk enable after tdr` 与 `desk enable after tdr, target 2` 两节。

`test/run-core.ps1` 的 `vopmmu bs` 一节共 11 条，覆盖蓝屏缓冲在自管区的固定 IOVA：起点 `0x01000000`、最大 48 MiB 的常量与目录项 `0x4`～`0xF`；整段 48 MiB、32 MiB、开发板 4K 的 8,100 页与 4096×2160 的 8,640 页都在区间内；越过段尾一页、48 MiB 加一页、起点前一页都不算；3D 表之后的那一页不属于蓝屏区间。

## 开发板判据

编译与主机单测通过不等于蓝屏路径可用：系统只在真蓝屏时调这两个 DDI。上板时按下面的顺序做，全过程不插拔线缆。

接管时打开分页并置就绪，提交模式之后备蓝屏缓冲：触发蓝屏前内核日志应已有 `disp.post: blue screen buffer ... taken and mapped at iova 0x01000000`，没有这一行时蓝屏不可用（Enable 返回失败），先按日志查备缓冲的 `W` 行。两个口模式不同时，看较大的那个口是否只在左上角按主目标的宽高显示。

1. 正常启动，确认不蓝屏，桌面与回归结果正常。
2. 两路都接着（缺省 `Hdmi1Port` 为 1，扩展桌面）：确认两台显示器都有桌面。
3. 在电脑上启动 Linkr 连拍，再在开发板运行：

   ```
   C:\rock5t\tools\notmyfault\notmyfaultc64a.exe -accepteula crash 0x01
   ```

4. 结果：Linkr 截图里有完整的蓝屏画面，不是黑屏或半屏；第二个口也输出停机画面。桌面按 AFBC 扫描时（`DeskCluster` = 3，用户态的 AFBC 主表面缺省打开）判据不变：Enable 一律给每个口写线性整表，截图是完整的蓝屏画面，不是画面错乱。
5. 之后重启开发板，回到 Windows。
6. 翻页中的蓝屏：拖动一个窗口使桌面持续翻页，同时触发第 3 步的测试蓝屏。结果：蓝屏画面持续可见，不在下一帧消失（Enable 写的整表覆盖影子寄存器里未生效的翻页）。

系统一次只对一个 target 调 Enable，选哪个 target 由系统按最近提交的 VidPn 状态决定。不论选中哪一个，Enable 都把其余仍在出画面的目标一起指到同一块蓝屏缓冲（`RkgDispCalcBsPick` 给出清单，`RkgDispPostBsEnableIova` 逐个写表，`driver/dispout_post.c`）：目标 0 有路径时恒在清单里（系统选中目标 0 时它是主目的地，没有路径记录时退回同号源；选中别的目标时目标 0 要有路径记录，`RkgDispCalcBsPick` 要求向它提供画面的源号小于 `RKG_DISP_SRC_COUNT`）；目标 1 要报进拓扑、接着显示器并且已点亮（`Port1AppliedValid`），否则不进清单。因此 Linkr 判据与 target 无关，但要求触发时第二个口在出画面。

判读 Linkr 的截图：

- 截图只有几十字节、内容是 `{"code":1,"message":"snapshot failed"}`，是 Linkr 的采集端没有信号，不是截到了画面而传输失败。这时第二个口在蓝屏期间没有输出，按判据不通过记，不按截图偶发失败重试。
- 第 3 步触发之前先截一张图，确认第二个口在出桌面；刚重启过 GPU 设备或刚换过拓扑时，等这一张截到桌面之后再触发。触发前就截不到画面时，失败与蓝屏路径无关。
- 蓝屏期间截不到画面而触发前有画面时，取回这一次开机的内核日志：从触发前最后一次 `stop device`（或开机）到触发为止，找第二个口的点亮、`port 1 bind` 与 `port 1 off` 行，确认触发时第二个口的状态。
- 蓝屏之后的重启会把这一次开机的日志滚到 `C:\rock5t\gpu\logs\rk3588gpu-kernel.log.1`，之后几次开机会把它覆盖，开机后先取回。按时间戳找蓝屏之前最后一行 `start device:` 起的一段，逐项看：
  - 第二个口有没有点亮：`disp.mode: port 1 mode change to`、`port 1 bind`；
  - 点亮之后有没有被关掉：`disp.mode: port 1 off`、`disp.hpd`（第二个口拔出）、`disp.power: port 1`（显示器关闭与唤醒）、`scdc watch port 1`（链路重建）；
  - 蓝屏缓冲是否备好：`disp.post: blue screen buffer`。
- 同时取回 `C:\Windows\MEMORY.DMP`（下一次蓝屏会覆盖它）。日志环里尚未落盘的行、`RKG_DISP` 的 `Bs.BsActive`、`Bs.BsSource`、`Port1.Port1AppliedValid`、`Mon.PortPowerOff[]` 与 DDI 计数表里 `SystemDisplayEnable`、`SystemDisplayWrite` 的次数都在转储里，可以看出系统选了哪个目标、Enable 是否成功、触发时驱动认为第二个口是否点亮。
- 刚重启过 GPU 设备时，按[设备重启之后的蓝屏](design.md#设备重启之后的蓝屏)，先确认日志里第二个口已点亮、Linkr 截到桌面，再触发。

蓝屏路径不写日志，开发板上只能看画面。DDI 计数在蓝屏之后读不到：重启后驱动内存不保留。排障见 [design.md](design.md#返回码)。

- 整卡复位之后、第一笔翻页之前（复位关窗标记置着）的蓝屏开窗只做单测与代码审查，开发板不主动触发这种蓝屏：要在复位返回到系统送来第一笔翻页之间（开发板实测约 2.2 秒）触发蓝屏，时机不可控。
- 报告了显示组件（`DisplayRtpm` 为 1）而两个口都关停、Cluster 窗口电源域关着时，Enable 返回失败、不访问寄存器。这一项只做代码审查，开发板不专门安排；遇到时的判据是蓝屏之后机器仍然写转储并重启（`C:\Windows\MEMORY.DMP` 的时间是这一次蓝屏），不是整机停止响应；转储里 `RKG_DISP` 的 `Pwr.PwrPdOff` 为 1、`BsActive` 为 0。
- 蓝屏画面的判据在显示器开着时做。显示器被显式关闭、第一个口停止输出期间（缺省配置）发生蓝屏时，第一个口没有信号，Linkr 上没有蓝屏画面，属于已知现状，见 [design.md 的“显示器关闭期间的蓝屏”](design.md#显示器关闭期间的蓝屏)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-22 | 0.0.1022.137 | 通过：Linkr 截到完整蓝屏画面（`Stop code: DRIVER_IRQL_NOT_LESS_OR_EQUAL (0xD1)`、`What failed: myfault.sys`），进度 0% 到 80% 都在画面上，约 11 秒后重启 |
| 2026-11-25 | 30.0.1125.1350 | 未判定：复制模式，Linkr 接第二个口。触发前约 90 秒刚重启过 GPU 设备，重启之后没有截图与日志；触发后约 9 秒与 17 秒的两张截图都是 `snapshot failed`（第二个口没有信号），随后两张落在重启过程中，最后两张是重启后的登录画面。第一个口未观察。要按上面的判读取回日志与转储后重做 |
| 2026-12-18 | 30.26.1217.1818 | 通过（复制模式 + AFBC 主表面）：触发前确认日志已有 `disp.post: blue screen buffer 33177600 bytes (8100 page(s)) taken and mapped at iova 0x01000000`、复制拓扑 `clone source 0`（`target 0` 3840×2160、`target 1` 1920×1080，`layout afbc`）且 Linkr 预截屏清晰输出桌面（123,694 B）；运行 `notmyfaultc64a.exe -accepteula crash 0x01` 后，Linkr 连拍清晰截得完整居中无错乱的停机画面（`Stop code: DRIVER_IRQL_NOT_LESS_OR_EQUAL (0xD1)`、`What failed: myfault.sys`），进度连续推进 `0% complete` → `70% complete` → `100% complete`，`C:\Windows\MEMORY.DMP`（1,181,758,360 B）完整落盘后自动重启回到 Windows（`gpu=OK`）并恢复扩展模式 |
