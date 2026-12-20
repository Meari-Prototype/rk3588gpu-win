# 常驻安装的参数、退出码与日志

本文件说明 `install-resident.ps1` 的参数、退出码、汇总行与日志行的含义。怎么用见 [README.md](README.md)。

- 文档号：`INS-SET-RES`。

## 参数

参数表以脚本的 `param()` 块为准。

| 参数 | 缺省值 | 作用 |
|---|---|---|
| `-PackageDir <目录>` | 空，取脚本所在目录 | 驱动包目录；给相对路径时转成绝对路径 |
| `-Display <值>` | `gpu` | 只接受 `gpu`。给别的值时报错，退出码 1，系统不改 |
| `-VirtualMonitor <值>` | 空 | `on` 启用、`off` 停用虚拟显示器；不给时新建的设备启用、已在场的保持原状（旧根设备停用的，组件设备也停用） |
| `-DryRun` | 关 | 只打印每一步的计划；不改系统，不要求管理员 |
| `-Force` | 关 | GPU 内核驱动、虚拟显示器与四个附属驱动都装：不按"同一个包已在运行"跳过 GPU 驱动，也不按内容标识跳过。ACPI 表仍按文件哈希比较，与系统的表相同时不换。别名 `-ForceAll`。旧显示设备的停用每次都判，不受影响 |
| `-CompareWith <文件>` | 空 | 只与 `-DryRun` 合用，不读设备，在电脑上预演各组件装不装。给 `build-info.txt` 时，各组件的内容标识只与这一份比较；给 `.json` 文件时，按其中的实装状态记录比较，规则与开发板上相同（没有记录、记为 `installing` 的组件照装），不比较记录的版本与设备的版本。只按排名安装的 `rk3xi2c`：给 `build-info.txt` 时依据是参照包自己的组件表，标识相同即判 `same`，本包版本更高也一样；给 `.json` 时不读开发板上的包目录，依据只有记录，本包 INF 的版本高于记录的 `installed_version` 或两者比较不了时预演为照装（开发板上该版本的包目录在场时，真装按内容判） |
| `-NoAudioNodes` | 关 | 选包根的 `ACPITABL-no-audio.DAT`，安装后不声明两个 HDMI 音频 I2S 节点；缺省选 `ACPITABL.DAT` |
| `-NoVulkan` | 关 | 不核也不装 Vulkan 的注册，透传给 `install-gpu.ps1` |
| `-GpuRoot <目录>` | `C:\rock5t\gpu` | 日志与工具拷贝的根目录；也传给子脚本 |
| `-UmdLogDir <目录>` | `C:\rock5t\tmp` | 清理 D3D 用户态驱动日志的目录 |
| `-UmdLogDays <天数>` | `7` | 日志保留天数，更早的删掉 |

- 位置参数关闭：参数按名字给，不按位置。
- `-DryRun` 也不写日志文件，日志路径为空。换表这一步只打印 `would:` 计划，不备份、不复制、不改注册表，也不调会写盘的子脚本。
- `-IddRoot` 已随虚拟显示器的安装一起删除：本参数不再存在。
- `-VirtualMonitor` 与 `idd\` 的关系见[安装选项](../../../virtual-display/config/install-options/README.md)。

## 退出码

| 退出码 | 末行 | 意思 |
|---|---|---|
| 0 | `RESULT: OK` | 全部步骤走完，没有待重启的组件 |
| 0 | `RESULT: DRYRUN (nothing was changed)` | 只打印了计划，系统未改 |
| 3010 | `RESULT: REBOOT PENDING (exit 3010)` | 有组件要求重启：`install-gpu.ps1` 回 3010（含设备类从 `ComputeAccelerator` 切回 `Display`）、旧显示设备还有一台停不住、`pnputil /restart-device` 回 3010、同包跳过且装前 `DisableAutoAcpiPostDeivce` 不是 0 又没有设备重启、换了 ACPI 表、`resident-recover.ps1` 回 3010、`install-idd.ps1` 回 3010，或附属驱动安装要求重启。原因写在 `hotupdate` 行 |
| 1 | `RESULT: FAILED` | 某一步失败，后面的组件未动；`-Display` 不是 `gpu` 时也是 1 |
| 1 | `ERROR: another install-resident.ps1 is running (mutex Global\rock5t-install-resident is held); nothing was changed.` | 另一个运行持有系统命名互斥体，本次不做任何修改 |
| 1 | `ERROR: -CompareWith ...` | `-CompareWith` 没与 `-DryRun` 合用、文件不在，或 `.json` 不是可用的实装状态 |

- 待重启时脚本不继续核对驱动版本，也不回退；重启后用同一个包再运行一次，实装状态记为装完的组件会跳过。
- 换表后打印 `ACPI table replaced: reboot to apply`，以 3010 结束。表相同时 `acpi` 行写 `same`，不要求重启。

## 汇总行

末尾 `=== result` 一节按下表顺序写十一行。未执行的步骤写 `not reached`。

| 行 | 管什么 | 常见的值 |
|---|---|---|
| `kmd` | GPU 内核驱动（含 D3D 用户态驱动） | `skipped (already <版本>)`、`skipped (already <版本>, content <标识>)`、`same (content <标识> as <依据>; keeps <旧版本>)`、`would install <版本>`、`installed <版本>, no extra restart`、`installed <版本>, device restarted`、`installed <版本>, REBOOT PENDING (install-gpu 3010 / restart-device 3010 / DisableAutoAcpiPostDeivce was not 0 when add-driver started the device / DisableAutoAcpiPostDeivce was not 0 at this boot and no device restart followed the write back / the HDMI display device is still enabled)`、`installed <版本>, REBOOT PENDING (device class ComputeAccelerator -> Display)`、`FAILED (...)` |
| `acpi` | `System32\ACPITABL.DAT` 与包里的表 | `same (already the package table)`、`would replace (reboot to apply)`、`replaced (reboot to apply)`、`differs, not replaced (run this command again after the reboot)`、`absent (the GPU device does not exist without it)`、`FAILED (...)` |
| `umd` | D3D 用户态驱动注册与拒绝名单 | `ok`、`denylist restored`、`would check`、`not checked (...)`、`FAILED (...)` |
| `displays` | 旧显示路径留下的设备 | `none present (nothing to stop)`、`left off (rk3588disp Start N, ACPI\RKCP3006\1 present)`、`left off (rk3588disp Start N, ACPI\RKCP3006\1 absent)`、`would stop whatever is still enabled`、带 `WARNING` 的 `left off (...)` |
| `vmon` | 虚拟显示器 | `skipped (...)` 或 `same (...)` 之后接 `, enabled` 或 `, disabled`、`installed <版本>, enabled`、`driver <版本>, disabled`（旧根设备迁移时另带 `, migrated from <旧实例> (disabled)`）、`not in the package`、`WARNING (...)` |
| `hdmirx` | HDMI 输入采集驱动（包带 `hdmirx\` 时安装） | `installed <版本>, device started`、`installed <版本>, driver store only (device not present)`、`installed <版本>, device present (status ..., problem ...)`、`not in the package`、`would install <版本>`、`FAILED (...)` |
| `hdmirxaud` | HDMI 输入音频驱动（包带 `hdmirxaud\` 时安装，紧跟采集驱动） | `installed <版本>, device started`、`installed <版本>, driver store only (device not present)`、`installed <版本>, device present (status ..., problem ...)`、`not in the package`、`would install <版本>`、`FAILED (...)` |
| `pl330dma` | 补丁版 `pl330dma`（包带 `pl330dma\` 时安装；构建给了 `-Pl330Dir` 才有） | `installed <版本>, N of 3 device(s) OK`、`installed <版本>, no device present`、`same (nothing to update; N of 3 device(s) OK)`、`not in the package`、`would install <版本>`、`FAILED (...)` |
| `rk3xi2c` | 补丁版 I2C 控制器驱动（包带 `rk3xi2c\` 时安装） | `installed <版本>, N of M device(s) OK`、`kept <设备的版本> (newer than the package <包内版本>, ranked install), N of M device(s) OK`、`kept <版本> on K device(s) (newer than the package <包内版本>, ranked install), REBOOT PENDING (...), N of M device(s) OK`、`installed <版本>, driver store only (device not present)`、`installed <版本>, REBOOT PENDING (...)`、`would install <版本>`、`not in the package`、`FAILED (...)` |
| `hotupdate` | 这次要不要重启系统 | `no-reboot (<设备有没有被重启，为什么>)`、`reboot (<原因；几条用分号隔开>)`、`would judge (<这一步按什么判>)` |
| `umd-logs` | 旧日志清理 | `deleted N of M (older than 7 days; K in use kept)`、`none (no folder)`、`would delete ...`、`WARNING (...)` |

- `skipped (already <版本>, content <标识>)`：内容标识与依据相同，依据的版本等于本包版本，不装。`same (content <标识> as <依据>; keeps <旧版本>)`：内容标识相同而版本不同，设备沿用旧版本，不装；`<依据>` 写 `installed-state.json`，设备在用版本的包目录在场时另写 `, confirmed by package <版本> on the device`。`kmd`、`vmon` 与四个附属驱动行都可能是这两种值。
- 有沿用旧版本的组件时，汇总块之后另有一行 `same content, previous version kept: <组件> <旧版本>, …`。
- `kmd` 行的 `no extra restart` 表示 `add-driver /install` 自己已经让设备用上新镜像：设备版本等于包版本，驱动日志里也多了一条 `start device: OK`。
- `hotupdate` 行的 `reboot` 与退出码 3010 同时出现；括号里的原因有一条以上时用分号隔开，顺序是 `install-gpu` 3010、`the HDMI display device is still enabled`、`restart-device` 3010、旧版 install-gpu 在设备启动时仍让 `DisableAutoAcpiPostDeivce` 不是 0、同包跳过且没有设备重启、换了 ACPI 表、`resident-recover` 3010、`install-idd` 3010。
- `acpi` 行的 `differs, not replaced (run this command again after the reboot)` 表示表与包不同，但 GPU 驱动未在本包上核对通过；重启后再次运行同一个包，脚本换表并要求再重启一次。
- `displays` 行的 `ACPI\RKCP3006\1 absent` 表示没有这个设备的记录，或只剩不在场记录（`Present` 为 False 或问题码 45）。新表上 `rk3588disp` 服务键还在时，这一行是 `left off (rk3588disp Start 4, ACPI\RKCP3006\1 absent)`。
- `displays` 行的 `WARNING` 表示某个旧显示设备没停住（问题码不是 22，`rk3588disp` 的 `Start` 也不是 4），它下次开机会启动。
- `umd` 行可能追加一句"有进程仍用旧 ARM64 用户态驱动"，它不改退出码。
- `hdmirx` 行与 `hdmirxaud` 行的 `driver store only (device not present)` 表示设备（`ACPI\RKCP3008\0` 与 `ACPI\RKCP3009\0`）还不存在（测试 ACPI 表未生效）：驱动包已进驱动库，装上新表并重启后设备随包启动。
- `pl330dma` 行不因设备忙而判失败：正在使用的 DMA 设备停不下来时旧绑定留到重启（`pnputil` 回 3010 已计入重启原因）；退回社区版用 `pnputil /delete-driver` 删补丁版的包。
- `rk3xi2c` 行按在场实例核对版本与 INF，另计正常启动的设备数，括号里列出状态不是 `OK` 的实例（例如停用的 `ACPI\RKCP3001\6=Error`）。这一步只按 Windows 的驱动排名绑定，不强制绑定。
  - `installed`：全部在场实例用的都是包内版本与本次发布的 INF。
  - `kept`：有实例用的版本比包内版本新，照实保留，不降级。装比板上旧的包（如对照包）时就是这样：`kept 30.0.1123.2213 (newer than the package 30.0.1123.1741, ranked install), 7 of 8 device(s) OK (ACPI\RKCP3001\6=Error)`。全部实例都保留时这一步没有要重启才完成的切换，`PnPUtil` 即使返回 3010 也不记重启原因（别的组件没有待重启时末行是 `RESULT: OK`）。只有一部分实例被保留时，版本后多 `on <台数> device(s)`。
  - 安装返回 3010、只有一部分实例被保留而其余已换到包内版本时，那些切换等重启完成：`hotupdate` 行记重启原因，`rk3xi2c` 行在状态台数前写 `REBOOT PENDING (<仍在包内版本上的台数> of <在场台数> device(s) on the package <包内版本> (INF <包在驱动库里的 INF>) take effect after the board reboots)`，脚本继续后续步骤并以 3010 退出。
  - 安装返回 3010、仍有实例的版本或 INF 不符时，行里写 `REBOOT PENDING (...)`，脚本继续后续步骤。
  - 安装未要求重启而有实例不符（版本低于包内版本，或版本相同而 INF 不是本次发布的包）时，行里写 `FAILED`。
  - 回退方法见[退回社区 I2C 驱动](README.md#退回社区-i2c-驱动)。

## 实装状态文件

`<GpuRoot>\installed-state.json` 记每个组件最近一次的结果，供下一次运行判断装不装。UTF-8 无 BOM 的 JSON：

```
{
  "schema": 1,
  "updated": "<ISO 8601 时间>",
  "run": { "package": "<包版本>", "dir": "<包目录>", "started": "<时间>", "state": "ok", "finished": "<时间>" },
  "components": {
    "kmd": { "state": "installed", "id": "<内容标识>", "package": "<包版本>", "installed_version": "<驱动版本>", "time": "<时间>", "row": "<汇总行>" }
  }
}
```

| 字段 | 内容 |
|---|---|
| `schema` | 1。不是 1、不是 JSON 或没有 `components` 时整份按读不出处理 |
| `updated` | 最近一次写文件的时间 |
| `run.package`、`run.dir` | 最近一次运行的包版本（`build-info.txt` 的 `version` 一行；没有这一行时取 GPU 驱动 INF 的版本）与包目录 |
| `run.state` | `in-progress`（运行中，或运行未完成）、`ok`、`reboot-pending`、`failed` |
| `run.started`、`run.finished` | 开始与结束的时间；运行中 `finished` 为空串 |
| `components.<组件>.state` | `installing`（开始安装，未记下结束）、`installed`（装完并核对通过）、`same`（内容相同，沿用旧版本）、`skipped`（内容相同，版本也相同） |
| `components.<组件>.id` | 写这一项时本包该组件的内容标识；细分行可以是 `not-in-package` |
| `components.<组件>.package` | 写这一项的包版本 |
| `components.<组件>.installed_version` | 设备在用的驱动版本。`acpi` 没有这一项；记 `installing` 时保留上一条记录的值 |
| `components.<组件>.time`、`components.<组件>.row` | 写这一项的时间与汇总行 |

- 记录的组件：`kmd` 与随它装的细分行（`umd-d3d`、`umd-d3d12`、`umd-vk-gl`、`umd-cl`、`hmft`、`mjmft`）、`acpi`、`vmon`、`hdmirx`、`hdmirxaud`、`pl330dma`、`rk3xi2c`。
- 键名以 `version` 结尾的值只放设备在用的驱动版本，包版本只写在 `package` 键里。
- 写法：先写同目录的 `installed-state.json.tmp` 并刷到磁盘，再改名替换。读不出的旧文件改名为 `installed-state.json.bad-<时间>` 保留。

## 日志

日志写在 `<GpuRoot>\logs\resident-<yyyyMMdd-HHmmss>.log`，屏幕与文件同内容。

| 行 | 意思 |
|---|---|
| `install-resident <时间> on <机器名>, package <目录>, -Display <值>` | 开头一行；带 `(DRY RUN: nothing is changed)` 或 `(-Force: the GPU driver, the virtual monitor and the four companion drivers are installed whatever their version or content; the ACPI table is still compared by its file hash)` 时表明本次模式 |
| `> pwsh -NoProfile -File <脚本> <参数>` 与 `(exit N)` | 子脚本的调用与退出码；子脚本输出逐行缩进两格并加竖线 |
| `UMD files: <清单> (<件式>)` | 本包按哪一件式核 |
| `package version: KMD (wddm) <版本>` | 本包的 GPU 驱动版本 |
| `content ids: <组件> <标识>, …` | 本包 `build-info.txt` 的组件行；没有组件行时写 `none in build-info.txt (every component is installed)` |
| `installed state <路径>: <n> component(s) recorded; last run: package <版本>, <状态>` | 读到的实装状态；上一次运行未完成时另写 `(it did not finish: components recorded as installing are installed again)` |
| `installed state <路径>: none yet: no component is skipped by its content this run ...` | 板上还没有实装状态，各组件都安装 |
| `installed state <路径>: not usable (<原因>): no component is skipped by its content this run ...` | 实装状态读不出，各组件都安装；写新记录之前旧文件改名为 `.bad-<时间>` |
| `installed state <路径>: not read (-CompareWith decides)`、`-CompareWith <文件>: <n> component record(s) compared instead of the devices` | `-CompareWith` 预演，不读板上的实装状态与设备 |
| `content <组件>: to install (<原因>)` | 该组件照装，括号里是原因，例如 `no record for <组件> in installed-state.json (none before this run)`、`... started installing <组件> and recorded no end (the run was interrupted)`、`content differs: ...`、`<细分组件> (installed with kmd): ...`；只按排名安装的 `rk3xi2c` 在依据只有记录时（设备在用版本的包目录不在，或 `-CompareWith` 给 `.json`）另有 `ranked install: the package driver <本包 INF 的版本> is newer than <设备的版本> on the devices, so installing moves the devices to it` 与两个版本比较不了时的 `ranked install: ... cannot be compared, so installing may move the devices to the package` |
| `content <组件>: <汇总行>: not installed (devices: <设备状态>)` | 该组件内容相同，不装。括号里是判定所依据的设备状态 `<n> device(s) on <版本>, problem <各在场实例的问题码>`，问题码按实例顺序以 `/` 分隔，例如 `problem 0/0/0/0/0/22/0/0`；GPU 内核驱动（`kmd`）另写 `, class Display, status OK; UMD and OpenCL registration match the package`。只按排名安装的 `rk3xi2c` 在设备状态之后另写两个版本：`; ranked install: the package driver <本包 INF 的版本> is older than <设备的版本> on the devices, which installing does not replace`，版本相同时写 `; ranked install: the package driver <版本> is the version on the devices`；设备在用版本的包目录核对过标识、本包版本更高时写 `; ranked install: the package driver <本包 INF 的版本> is newer than <设备的版本> on the devices; the content id matches package <设备的版本> on the device, so the devices keep their driver`，两个版本比较不了时写 `; ranked install: ... cannot be compared; the content id matches ...`。`-CompareWith` 预演不读设备，括号里写 `devices not read: -CompareWith`，`rk3xi2c` 的两个版本写作 `... per <记录或参照的文件>`，参照的 `build-info.txt` 核对过标识时写 `the content id matches <参照的文件>` |
| `the device runs this package, not skipped: <原因>` | GPU 设备已是本包，但 OpenCL 注册不符或实装状态没有记着本包版本的 `kmd` 已装完，不整步跳过 |
| `OpenCL registration: <原因>` | GPU 软件键的 OpenCL 注册与本包不符，GPU 驱动照装 |
| `note: the previous holder of Global\rock5t-install-resident ended without releasing it (interrupted run)` | 上一次运行未释放互斥体就结束（中途蓝屏或被结束），本次取得互斥体 |
| `WARNING: <组件> not recorded as <状态> in <路径> (...)`、`WARNING: could not write <路径> (...)` | 实装状态写不下来；安装继续，下次运行对没有记录的组件照装 |
| `installed state: <路径>` | 结果块之后，实装状态文件的位置；`-DryRun` 不写 |
| `DisableAutoAcpiPostDeivce: <类型> <值>` 或 `absent` | 装前的值；`absent` 表示这个值没有 |
| `Parameters\GpuDisplay: <值>` 或 `unset (driver default 1)` | 装前的长期显示开关 |
| `GPU ACPI\RKCP3005\0: status ..., class ..., problem ..., INF ..., version ...` | GPU 设备的现状；不在场写 `absent` |
| `old display path: rk3588disp service Start <值>; ACPI\RKCP3006\1 ...` | 旧路径留下的服务与 HDMI 显示设备现状。设备没有记录时写 `absent (normal on the new ACPI table: no DSP0 / RKCP3006 node)`；只剩不在场记录时在括号里再加 `; not-present PnP record: Present False, status Unknown, problem 45 = CM_PROB_PHANTOM` |
| `IDD  <实例>: present ..., status ..., problem ..., version ...` | 每个虚拟显示器节点一行；问题码取 `ConfigManagerErrorCode` |
| `KMD  ACPI\RKCP3005\0: ...` | 驱动是否已是本包（状态、类、问题码、INF、版本、驱动库文件） |
| `ACPITABL.DAT: same as the package (untouched)` | 系统表与包里的同哈希，第 4 步不动 |
| `ACPITABL.DAT: differs from the package one; step 4 replaces it after the GPU driver is verified (old table backed up)` | 表与包不同；第 4 步在驱动核对通过后换表 |
| `WARNING: no <System32\ACPITABL.DAT>: the GPU device does not exist without it ...` | 系统没有表，GPU 设备不存在 |
| `would then: write Parameters\GpuDisplay = 1 and DisableAutoAcpiPostDeivce = 0, flush` | `-DryRun` 打印的开关写入 |
| `=== 4. ACPI table (System32\ACPITABL.DAT)` | 换表这一步的开头；表相同时下一行写 `already is this table (identical): unchanged` |
| `=== 6c. HDMI input capture driver (hdmirx)` | 采集驱动这一步的开头；包不带 `hdmirx\` 时下一行写 `not in the package (no hdmirx\): ...` |
| `> pnputil.exe /add-driver <包>\hdmirx\rk3588hdmirx.inf /install` 与 `(exit N)` | 采集驱动的安装命令与退出码 |
| `=== 6d. HDMI input audio driver (hdmirxaud)` | 输入音频驱动这一步的开头；包不带 `hdmirxaud\` 时下一行写 `not in the package (no hdmirxaud\): ...` |
| `> pnputil.exe /add-driver <包>\hdmirxaud\rk3588hdmirxaud.inf /install` 与 `(exit N)` | 输入音频驱动的安装命令与退出码 |
| `=== 6e. patched pl330dma driver` | 补丁版 `pl330dma` 这一步的开头；包不带 `pl330dma\` 时下一行写 `not in the package (no pl330dma\): ...` |
| `> pnputil.exe /add-driver <包>\pl330dma\pl330dma.inf /install` 与 `(exit N)` | 补丁版 `pl330dma` 的安装命令与退出码 |
| `ACPI\ARMH0330\*: driver <版本> installed; N of 3 device(s) OK` | 补丁版装完后三个 DMA 设备的状态逐个汇总 |
| `=== 6f. patched rk3xi2c driver` | 补丁版 I2C 驱动的安装步骤。包无 `rk3xi2c\` 时写 `not in the package (no rk3xi2c\): ...` |
| `would: pnputil.exe /add-driver <包>\rk3xi2c\rk3xi2c.inf /install (driver <版本>, devices ACPI\RKCP3001\*)` | `-DryRun` 打印计划命令、INF 版本和实例匹配式 |
| `would then: verify on present ACPI\RKCP3001\* that every device uses version <版本> with the published oemNN.inf (installed), or a newer version (kept: a ranked install does not replace a newer driver)` | `-DryRun` 打印这一步装后核对的口径：等于包内版本且 INF 是本次发布的 INF 算已装上，高于包内版本算保留 |
| `ACPI\RKCP3001\*: INF <oemN.inf>, version <版本>; N of M device(s) OK (...)` | 各在场控制器已绑定补丁版，括号中列出状态异常的实例 |
| `ACPI\RKCP3001\*: version <设备的版本> (INF <oemN.inf>) kept (newer than the package <包内版本>, store INF <oemM.inf>; ranked install, not replaced); N of M device(s) OK (...)` | 各在场控制器用的版本比包内版本新，照实保留。`oemN.inf` 是设备在用的 INF，`oemM.inf` 是包在驱动库里的 INF；几个不同的版本都保留时都写出，只有一部分实例被保留时另写 `K device(s) on the package <包内版本> (INF <oemM.inf>)` |
| `ACPI\RKCP3008\0: not present (the new ACPI table is not applied yet); ...` | 设备不存在，驱动包只进驱动库 |
| `ACPI\RKCP3008\0: status OK, class Camera, driver <版本>` | 设备随新表出现并已启动 |
| `would: pwsh -NoProfile -File install-gpu.ps1 -PackageDir <包> -SsdtOnly -SsdtReplace -GpuRoot <GpuRoot>` | `-DryRun` 打印的换表命令；随后两行写备份位置与重启 |
| `ACPI table replaced: reboot to apply` | 换表成功；脚本随后以 3010 结束 |
| `after the restart: status ..., class ..., problem ..., version ... (want OK, Display, 0, <版本>)` | 本脚本重启 GPU 设备后的核对结果 |
| `after add-driver /install: status ..., class ..., problem ..., version ... (want OK, Display, 0, <版本>)` | 不重启设备时对设备的核对结果；四项不符即判失败 |
| `same package already running, UMD registered: skipped (<原因>) (device: <设备状态>)` | GPU 驱动整步跳过：设备已是本包，注册正确，实装状态记着本包版本的 `kmd` 已装完。行末是判定所依据的设备状态：状态、类、问题码、INF、版本与驱动库目录，与第 2 步的 `KMD` 行相同 |
| `same content as the package on the device, UMD registered: not installed` | GPU 驱动按内容标识不装 |
| `denylist: <路径> = package (...)` | 拒绝名单与包同字节 |
| `denylist: <路径> differs from the package (umd-off earlier?): writing it back` | 拒绝名单被改过，正在写回 |
| `WARNING: still running the previous ARM64 UMD (pinned; ...)` | 某进程还钉着旧用户态驱动，重启后才换 |
| `klog mark <字节数> <File ID>` | 装包前写下的内核日志标记，供装后数 `start device: OK` |
| `<设备>: absent, nothing to disable` | 设备没有记录，不调 pnputil |
| `<设备>: absent (not-present PnP record: Present False, status Unknown, problem 45 = CM_PROB_PHANTOM), nothing to disable` | 只剩不在场记录（新 ACPI 表上的 HDMI 显示设备），按不存在处理，不调 pnputil |
| `<设备>: already disabled (problem 22 (disabled, disconnected)), not touched` | 装前已停用，脚本不调 pnputil、不改服务的 `Start` |
| `<设备>: disable-device exit <N>, problem <码>; <服务> Start = 4 instead (...)` | 设备停不掉，改服务 `Start` = 4；下次开机不启动那个驱动 |
| `WARNING: <设备> is still enabled: disable-device exit <N>, problem <码>, no service key to fall back on` | 设备停不掉，也没有可改的服务键 |
| `not-present node <实例>: left alone` | 不在场的虚拟显示器节点不动 |
| `RK3588IDD: no present device, nothing to stop` | 包没有虚拟显示器，第 6 步无事可做 |
| `<脚本> -> <GpuRoot>\tools\` | 工具已拷到板上固定位置 |
| `deleted N old UMD log(s); kept K in use; ...` | 清理结果 |
| `DisableAutoAcpiPostDeivce: <旧值> -> <新值> (registry flushed)` | 写值的结果；键以可写方式打开后 `SetValue` 再 `Flush` |
| `GpuDisplay: <旧值> -> 1 (registry flushed)` | 同上，写长期显示开关 |
| `WARNING: could not write DisableAutoAcpiPostDeivce back to 0 (...)` | 写回出错；值留到下次开机 |
| `FAILED: <原因>`、`recovery without uninstalling: ...` | 失败原因与不卸载的恢复入口 |
| `REBOOT REQUIRED (pnputil asked for it; not rebooting): ...` | 需要重启，并给出重启进入 Windows 的命令 |

## 调用的子脚本

| 时机 | 命令 |
|---|---|
| 第 1 步核包 | `install-gpu.ps1 -VerifyOnly -Variant wddm -PackageDir <包> -DriverOnly`（给 `-NoVulkan` 时透传）。调用前先检查包目录，不完整时不调用：带 `PARTIAL-SYNC.txt` 时写 `FAILED: PARTIAL-SYNC.txt in <包> ('<该文件的第一个非空行>'): this directory holds only part of the package ...`；没有 `SHA256SUMS` 时写 `FAILED: no SHA256SUMS in <包>: the package cannot be verified ...`；子目录缺自己的清单时写 `FAILED: subdirectory SHA256SUMS missing in <包>: idd\SHA256SUMS (idd\install-idd.ps1 checks the virtual monitor files against it); vulkan\SHA256SUMS (vulkan\install-vulkan.ps1 checks the Vulkan ICD files against it); the install would stop when it reaches that component ...`，只列缺的那几份（包带 `idd\` 时查 `idd\` 的；包带 `vulkan\install-vulkan.ps1` 且没给 `-NoVulkan` 时查 `vulkan\` 的）。三种错误行都以 `sync it with -Mode package, then run this again` 结尾，要求先把整个包目录补全再运行；末行 `RESULT: FAILED`，退出码 1 |
| 第 3 步 GPU 驱动 | `install-gpu.ps1 -Variant wddm -PackageDir <包> -DriverOnly -NoRollback -NoRestart -GpuRoot <GpuRoot>`，第 1 步核包通过时另给 `-PackageVerified`，第 1b 步装好日志目录的表时另给 `-LogAclDone`（两项的含义见[首次安装的参数](../first-install/reference.md)）；随后 `pnputil.exe /restart-device ACPI\RKCP3005\0`，等设备回到 `OK` 再核类与版本 |
| 第 4 步换表 | `install-gpu.ps1 -PackageDir <包> -SsdtOnly -SsdtReplace -GpuRoot <GpuRoot>`，另给的两项同第 3 步：先把旧表备份到 `<GpuRoot>\backup\<时间>\ACPITABL.DAT`，再复制包里的表；子脚本以 0 或 3010 都算成功，脚本再核对系统表哈希 |
| 第 5 步写回拒绝名单 | `resident-recover.ps1 -Mode umd-on -PackageDir <包> -GpuRoot <GpuRoot>` |
| 第 6b 步虚拟显示器 | `idd\install-idd.ps1`：组件驱动进驱动库后把扩展 INF 装到 GPU 设备上，系统建出组件设备（硬件 ID `SWC\RKCP3005_RK3588IDD`，实例路径 `SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&...`；按硬件 ID 认）；等不到组件设备时回 3010，不迁移；组件设备在场且停用时加 `-DriverOnly` 换驱动，在场且启用时原地升级；旧根设备用 `pnputil /remove-device` 删掉；启用与停用分别走 `pnputil /enable-device` 与 `pnputil /disable-device` |
| 第 6 步停用旧显示设备 | `pnputil.exe /disable-device ACPI\RKCP3006\1`，或 `<IDD 实例>`；HDMI 显示设备停不掉时写 `rk3588disp` 服务的 `Start` = 4。设备不存在、只剩不在场记录或已停用时不调 |
| 第 6c 步采集驱动 | `pnputil.exe /add-driver <包>\hdmirx\rk3588hdmirx.inf /install`：设备在场即启动；设备不存在时只进驱动库，退出码 0 |
| 第 6d 步输入音频驱动 | `pnputil.exe /add-driver <包>\hdmirxaud\rk3588hdmirxaud.inf /install`：设备在场即启动；设备不存在（新表未生效）时只进驱动库，退出码 0 |
| 第 6e 步补丁版 pl330dma | `pnputil.exe /add-driver <包>\pl330dma\pl330dma.inf /install`：按驱动排名替换三个 `ACPI\ARMH0330` 设备；有设备停不下来时退出码 3010（计入重启原因） |
| 第 6f 步补丁版 rk3xi2c | `pnputil.exe /add-driver <包>\rk3xi2c\rk3xi2c.inf /install`。Windows 按驱动排名选择 `ACPI\RKCP3001` 的驱动 |

- 装前备份由 `install-gpu.ps1` 做，归[首次安装](../first-install/README.md)。

## 固定的名称与键

| 名称 | 用途 |
|---|---|
| `ACPI\RKCP3005\0` | GPU 设备实例 ID |
| `ACPI\RKCP3006\1` | 旧路径的 HDMI 显示设备实例 ID；只报告与停用 |
| `ACPI\RKCP3008\0` | HDMI 输入采集设备实例 ID；随测试 ACPI 表的 `HRX0` 节点出现，包带 `hdmirx\` 时由本入口安装 |
| `ACPI\RKCP3009\0` | HDMI 输入音频设备实例 ID；随测试 ACPI 表的 `HRXA` 节点出现，包带 `hdmirxaud\` 时由本入口安装 |
| `ACPI\ARMH0330\*` | PL330 DMA 控制器的三个实例（固件 DSDT 自带）；包带 `pl330dma\` 时本入口把它们换到补丁版 |
| `ACPI\RKCP3001\*` | 固件中的 I2C 控制器实例。包带 `rk3xi2c\` 时参与补丁版安装核对 |
| 以 `ROOT\` 或 `SWD\` 开头、含 `RK3588IDD` 的匹配式 | 旧路径留下的虚拟显示器根设备（`ROOT\DEVGEN\RK3588IDD`、`SWD\DEVGEN\RK3588IDD`），与扩展 INF 建出的组件设备（`SWD\DRIVERENUM\{<ExtensionId>}#RK3588IDD&...`）；组件设备另按硬件 ID `SWC\RKCP3005_RK3588IDD` 区分 |
| `HKLM:\SYSTEM\CurrentControlSet\Control\GraphicsDrivers` | 开机显示设备的开关 `DisableAutoAcpiPostDeivce` 所在的键 |
| `HKLM\SYSTEM\CurrentControlSet\Services\rk3588gpu\Parameters` | 长期显示开关 `GpuDisplay` 所在的键 |
| 设备的软件键（`Control\Class\<类 GUID>\<序号>`） | `UserModeDriverName`、`UserModeDriverNameWow`、`OpenCLDriverName`、`OpenCLDriverNameWow` 在这里 |
| `<GpuRoot>\installed-state.json` | 实装状态，见[实装状态文件](#实装状态文件) |
| `Global\rock5t-install-resident` | 运行时持有的系统命名互斥体，同一时间只允许一个运行修改设备与实装状态 |
| `rk3588disp` | 旧路径的 HDMI 显示驱动服务名；只在设备停不掉时把它的 `Start` 设成 4 |
