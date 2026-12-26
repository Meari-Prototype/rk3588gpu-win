# 接口版本与特性握手的测试

## 主机单测

命令：

```
pwsh -NoProfile -File test\run-core.ps1
```

结果：`hosttest_core` 0 FAIL。本模块的三节：

- H34：初始化表、`PHYSICALADAPTERCAPS`、`QUERYSEGMENT4` 的输出与段描述按镜像结构核对大小与偏移，共 11 条。
- KMD-HWS-VER：开关取值（没有、0、1、2、`0xFFFFFFFF`）乘以系统回答（允许、不允许、回调失败），核对 `RkgHwSchPlan` 的判定与节点三个位；另把缺省、0、1、一次性的 2 四种取值经 `RkgHwSchRegMap` 与 `RkgHwSchNormalize` 送进 `RkgFeatureSupport`，核对 HWSCH 能力查询的回答与版本范围，共 46 条。
- H40：系统侧查询的三条路（`iface`、`qfs`、`ife`）的选路与答复整理，三条路乘三种答复共 33 条。真实输入取开发板上 `HWSCH` 的回调答复（成功、`os allows 0`）与接口 2 版 56 字节、1 版 48 字节。

## 开发板测试

工具：`kmtprobe -wddm27caps`；回归脚本 `run-stage2-t4b.ps1`。改开关后要重启 GPU 设备，驱动在 `DriverEntry` 读一次开关。

1. 生成级别 30 的驱动包并安装，`Parameters\HwSch` 不设（缺省报告支持，INF 写 1；板上旧包写成 0 时先删掉这个值），重启 GPU 设备，查内核日志。

   结果：`loaded` 行写 `(WDDM 3.0 interface 0xf003 display, ABI 5)`（`GpuDisplay` 写 0 时是 `render-only`）与 `DxgkInitialize 0x00000000`；`start device:` 行写 `(WDDM 3.0, driver interface version 0xf003)`，后面系统传入的是 `dxgkrnl interface version 0x11007 size 480`；`I hwsch: no Parameters\HwSch (default): …`、`feature: HWSCH os enabled <0|1> …`、`hwsch: switch 1, os allows <0|1> (query ok <0|1>)`；系统允许时另有 `hwsch: hardware scheduling declared on node 0 (…)`。级别 2.7 的包写的是 `(WDDM 2.7 interface 0xc004 …)`。
2. 运行回归。

   ```
   pwsh -NoProfile -File <包目录>\run-stage2-t4b.ps1 -Package <包目录> -Resident -Session1 -GlExpect pass
   ```

   结果：`RESULT: PASS (0 failed step(s))`。
3. 读三个能力位。

   ```
   kmtprobe-arm64.exe -wddm27caps
   ```

   结果：不设开关（缺省报告支持）时 `HwSchSupported=1`，`HwSchEnabled`、`HwSchEnabledByDefault` 由系统按缺省策略给（板上 `HwSch` = 1 时的读数是 `HwSchEnabled=1 HwSchEnabledByDefault=0`，见 `docs/testing/board/kmt-tools/README.md` 的同格式行），末行 `RESULT PASS`。写 `Parameters\HwSch` = 0 并重启 GPU 设备后回到 `HwSchSupported=0 HwSchEnabled=0`。
4. 设 `HwSch` = 3（只询问），重启 GPU 设备，再查日志并读能力位。

   ```
   pnputil /restart-device ACPI\RKCP3005\0
   ```

   结果：`feature: HWSCH os enabled <0|1> ver <v> known <0|1> drv <0|1> cfg <0|1> via <路>`、`hwsch: switch <v>, os allows <0|1> (query ok 1)`、`hwsch: hardware scheduling not declared: switch 3: query the OS only, no support declared`；`GetNodeMetadata` 在 `start device: OK` 之后才被调用；`HwSchSupported` 变为 1。
5. 设 `HwSch` = 2（一次性打开，复测前需删除服务键 `DriverRegKeyPersistentState` 下的同名 `HwSch` 值）或 1，重启 GPU 设备，再查日志与能力位。

   结果：`hwsch: switch 1, os allows 1 (query ok 1)`、`hwsch: hardware scheduling declared on node 0 (…)`、`ddi: hardware scheduling DDIs hooked (…)`；`GetNodeMetadata` 对节点 0 报 `sched 1/1/0`、对所有已启用视频节点报 `sched 0/0/0`（视频节点照常报出并按需上电，详判见切片 `VID-ENG-NODE:hwsch-nodes`）；`kmtprobe` 的 2.7、2.9 两行报 `HwSchEnabled` = 1。
6. 测完按上板前的记录恢复开关（缺省删除 `HwSch` 即缺省报告支持；要关就写 0）与系统开关，重启 GPU 设备或整板。

### 缺省状态（切片 `KMD-HWS-VER:default-on`）

不写开关、不重启 GPU 设备，一次服务会话里读三样：注册表 `Parameters\HwSch`（缺省态为没有这个值或 1；0、2、3 判 SKIP，说明板上是显式关、一次性或只询问）、内核日志里本次驱动加载的握手段、`kmtprobe -wddm27caps` 的能力位。判据由读数之间的关系推出，不写死这台机器上系统会怎么开：

- 日志有 `hwsch: hardware scheduling declared on node 0 (ContextSchedulingSupported 1, RingBufferFenceRelease 1, MaxInFlightHwQueueBuffers 0)` 与 `feature: HWSCH os enabled 1` 时，节点 0 的 `GetNodeMetadata` 行必须是 `sched 1/1/0`，`kmtprobe` 必须 `HwSchSupported=1 HwSchEnabled=1`。
- 日志是 `hwsch: hardware scheduling not declared: the OS does not allow hardware scheduling`（或查询失败）时，节点 0 必须是 `sched 0/0/0`，`kmtprobe` 必须 `HwSchSupported=1 HwSchEnabled=0`：驱动报告了支持、系统没有打开，这是系统设置与系统策略的结果。
- `HwSchEnabledByDefault` 只记录，不作判据：它的取值是系统的缺省策略，驱动不参与决定。
- 时长预算 45 秒（读注册表与日志文件各不到 5 秒，`kmtprobe -wddm27caps` 一次不到 5 秒，其余留给慢启动；板上尚未实测整片用时）。

## 判据汇总

本表列出本模块的源码范围与本机单测（`L2`）：`L2` 可直接在本机运行表中命令。

`源码` 行只列本模块自己实现开关读取、握手判定与节点三个位的文件：`driver/feature.c` 里的 `RkgHwSchReadSwitch`、`RkgHwSchLoadValue`，`driver/ddi.c` 里的挂表、`driver/ddi_misc.c` 里的 `GetNodeMetadata` 与 `driver/ddi_ctx.c` 里的 `CreateContext` 拒绝，`driver/hwq.h` 与 `driver/hwq_calc.c` 里的 `RkgHwSchRegMap`、`RkgHwSchNormalize`、`RkgHwSchPlan`、`RkgHwSchNodeFlags`；两份 INF 的缺省值也是本模块的输入。`driver/ddi.c` 同时含显示 DDI 与其余开关，`driver/feature.c` 同时含特性接口与 `HwFlipQueue`、`Vrr` 两个开关，别的模块改它们时本模块的读数也会变旧，这一层无法再细分。

同目录的 `board-checks.psd1` 登记切片 `default-on`（不写开关、不重启，45 秒预算）：读注册表缺省态、本次加载的握手段与 `kmtprobe -wddm27caps`，按"声明了就该 `HwSchEnabled=1`、节点 0 报 `sched 1/1/0`；系统不允许就该 `HwSchEnabled=0`、节点 0 报 `0/0/0`"推期望。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `gpu-win:driver/ddi.c`、`gpu-win:driver/ddi_ctx.c`、`gpu-win:driver/ddi_misc.c`、`gpu-win:driver/feature.c`、`gpu-win:driver/hwq.h`、`gpu-win:driver/hwq_calc.c`、`gpu-win:driver/rk3588gpu.inf`、`gpu-win:driver/rk3588gpu-mcdm.inf` | — |
| `unit` | L2 | `pwsh -NoProfile -File test/run-core.ps1` | `^SELFTEST-CORE: PASS$` |
| `default-on` | 切片 | `KMD-HWS-VER:default-on` | — |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-28 | 0.0.1028.125 | 接口 2.7 档：第 1～4 步通过。系统回答 `os allows 0`；另设 `GraphicsDrivers\HwSchMode` = 2 并重启、设 `Features\0` 的 `Enabled` 与 `AllowExperimental` 为 1 后仍为 0 |
| 2026-10-31 | 0.0.1031.1456 | 级别 30：设 `HwSch` = 1 后系统回答允许，硬件调度 DDI 挂表，`kmtsmoke -hwqueue` 经硬件队列提交；删开关后回到原来的提交路径 |
| 2026-10-31 | 0.0.1031.1959 | 级别 30、开关缺省：宿主整套回归 0 失败 |
