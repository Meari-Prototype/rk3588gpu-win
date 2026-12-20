# 回退行为验证的测试

本文件写回退验证各工具的用法与判读，以及把它们串成一次完整验证的开发板判据、预期结果与验证记录。EME 能力页在本文件写全；其余工具的用法见各自模块的 `testing.md`（清单见 [README.md](README.md) 的工具表）。

## EME 能力页

`mesa/tests/eme/eme-caps.html` 是单个 HTML 文件，查询浏览器对每个 key system 报告什么能力。应用播放受保护内容经过浏览器的加密媒体扩展（EME），本页不放视频，只查能力。页面不联网、不引用外部资源，没有 `video`、`audio` 元素与动画。

### 画什么

深灰底（`#303030`）浅灰等宽字的静止文字页。打开后先只有一行 `running`；全部查完（或总时长 60 s 到）后一次写出全部结果行，改标题为 `EME DONE`，之后画面不再变化。画面只变一次，没有大面积亮暗交替，符合 [测试画面的防闪烁规则](../../../testing/display-safety.md)。

### 查什么

9 项配置按顺序逐项查询。每项的 `initDataTypes` 都是 `['cenc']`，视频类型都是 `video/mp4; codecs="avc1.42E01E"`，音频类型都是 `audio/mp4; codecs="mp4a.40.2"`；区别只在 key system 与要求的视频 robustness：

| 序号 | key system | 视频 robustness | 查它做什么 |
|---|---|---|---|
| 1 | `org.w3.clearkey` | 空 | 对照项：纯软件实现、无硬件要求，这一项必须成功；它失败说明浏览器环境有问题，其余各项结论不可信 |
| 2～4 | `com.microsoft.playready.recommendation` | `3000`、`2000`、`150` | PlayReady 推荐档：robustness 数字对应 PlayReady 的三个安全级别，从高到低各查一遍 `[推断]` |
| 5 | `com.microsoft.playready.hardware` | 空 | PlayReady 硬件 DRM 的 key system `[网页: https://learn.microsoft.com/en-us/windows/uwp/audio-video-camera/playready-encrypted-media-extension]` |
| 6 | `com.microsoft.playready` | 空 | 基础 PlayReady |
| 7～9 | `com.widevine.alpha` | `HW_SECURE_ALL`、`SW_SECURE_DECODE`、`SW_SECURE_CRYPTO` | Widevine 的硬件级与两个软件级 robustness `[推断]`；板上没有 Widevine 时记“没有 Widevine”，不算失败 |

每项依次经过四步：`navigator.requestMediaKeySystemAccess` 申请 → 成功时读 `getConfiguration()` 回报的视频 robustness → `createMediaKeys()` 建键 → `getStatusForPolicy` 存在时对 `1.0`、`1.4`、`2.2`、`2.3` 各查询一次 `{minHdcpVersion: v}`；方法不存在时写 `getStatusForPolicy=missing`。每个异步调用 10 s 超时，超时写 `timeout`。`minHdcpVersion` 的取值与返回的状态串见 MDN 的 `MediaKeys.getStatusForPolicy` 一页 `[网页: https://developer.mozilla.org/en-US/docs/Web/API/MediaKeys/getStatusForPolicy]`。

### 输出行

每行同时 `console.log`；浏览器带 `--enable-logging --v=1` 时进用户数据目录的 `chrome_debug.log`。`rob=` 是本项要求的视频 robustness，为空写 `-`；`conf_rob=` 是浏览器回报的，为空或取不到也写 `-`。要求的与回报的可能不同：浏览器可以按硬件情况降档。

| 行 | 含义 |
|---|---|
| `EME ks=<ks> rob=<r> access=ok conf_rob=<r>` | 申请成功 |
| `EME ks=<ks> rob=<r> access=<错误名: 消息> conf_rob=-` / `access=timeout conf_rob=-` | 申请失败或超时；这一项后面不再有行 |
| `EME ks=<ks> rob=<r> keys=ok` / `keys=<错误名>` / `keys=timeout` | `createMediaKeys()` 的结果；只在 `access=ok` 时有 |
| `EME ks=<ks> rob=<r> hdcp=<v> status=<结果\|错误名\|timeout>` | HDCP 策略查询，`<v>` 是 `1.0`、`1.4`、`2.2`、`2.3` 之一；`<结果>` 取值 `usable`、`output-restricted`、`output-downscaled`、`usable-in-future`、`status-pending`、`internal-error`、`expired`、`released` `[网页: https://developer.mozilla.org/en-US/docs/Web/API/MediaKeys/getStatusForPolicy]` |
| `EME ks=<ks> rob=<r> getStatusForPolicy=missing` | 浏览器没有实现 `MediaKeys.getStatusForPolicy` |
| `EME NOTE 60 s deadline reached, remaining checks skipped` | 总时限到了还有没查完的项：这行之后的结果不完整 |
| `EME RESULT configs=9 access_ok=<n> keys_ok=<n> usable=<n> restricted=<n> errors=<n> ua="<ua>"` | 汇总行：`access_ok` 申请成功数；`keys_ok` 建键成功数；`usable` 查询结果为 `usable` 的次数；`restricted` 查询结果为 `output-restricted` 或 `output-downscaled` 的次数；`errors` 失败与超时调用的次数（`getStatusForPolicy=missing` 不算错误）；`ua` 是浏览器的 User-Agent |

### 怎么打开

电脑与开发板相同：浏览器指向本文件的 `file://` 路径，加独立的 `--user-data-dir` 空目录，不改系统缺省配置：

```
chrome.exe --user-data-dir=<空目录> --allow-file-access-from-files --no-first-run --no-default-browser-check --enable-logging --v=1 file:///<路径>/eme-caps.html
```

`--allow-file-access-from-files` 不能省：`file://` 页面在浏览器里是 unique origin，EME 拒绝在 unique origin 建键，`keys` 一行会返回 `NotSupportedError: EME use is not allowed on unique origins`，后面就没有 `hdcp` 行了。在本机的 Chrome 上实测：不加这个参数时 `keys` 行返回该错误，`access` 行与 `EME RESULT` 仍然输出。Edge 的开关相同。

结果：几秒内页面写出全部行；判读先看 `EME RESULT`，再看 `org.w3.clearkey` 一行是不是 `access=ok`。从 `chrome_debug.log` 里取 `EME ` 开头的行即是全部输出。

## 开发板判据

这一节把四个工具串成一次完整的板上验证。前提：驱动包已装，包里带 `opmprobe.exe` 与 `kmtprobe-arm64.exe`；开机时是复制模式，第一个口接 Linkr（远程通道），第二个口接 Pixio；管理员 PowerShell。全程不插拔线缆；可见画面只有桌面与 EME 页的静止文字，符合 [测试画面的防闪烁规则](../../../testing/display-safety.md)。

1. 复制 EME 页到板上：

   ```
   ssh <开发板> "New-Item -ItemType Directory -Force C:\rock5t\tmp\eme"
   scp mesa/tests/eme/eme-caps.html <开发板>:C:/rock5t/tmp/eme/
   ```

2. 装包，重启一次。结果：内核日志里 OPM 四个版本的查询行带接口名与 `no OPM certificate`；每次添加设备有一行 `protected content:`；名表里的接口没有 `W ddi: QueryInterface` 行；名表外的接口每次查询有一行不带名字的 `I` 行和一行 `W` 行（行的格式见 [OPM 如实回答的日志行](../opm/reference.md)）。

3. 运行回归。包已装好，`-SkipInstall` 让回归不重装：

   ```
   ssh <开发板> "pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\run-stage2-t4b.ps1 -Package C:\rock5t\drivers\rk3588gpu\<版本> -Resident -SkipInstall -Session1 -VulkanExpect gfx -GlExpect pass"
   ```

   结果：0 失败；Linkr 截图是桌面。

4. 在会话 1 运行 OPM 探针：

   ```
   & C:\rock5t\tmp\x8-run1.ps1 -Name opm -Probe <包里的 opmprobe.exe> -ProbeArgs ''
   ```

   结果：`TEST opm_not_initialized PASS`。每行 `get=`、`start=` 的错误码与内核日志里有无新的 `QueryInterface` 行，按实际情况记进 [opmprobe 的测试](../opm/testing.md)的验证记录。

5. 运行受保护会话探针：

   ```
   C:\rock5t\drivers\rk3588gpu\<版本>\kmtprobe-arm64.exe protsess
   ```

   结果：`TEST protsess_rejected PASS`，没有蓝屏。`create=` 的状态码记进 [受保护会话与硬件保护分配的测试](../protected-session/testing.md)的验证记录。

6. EME 页，Edge：

   ```
   ssh <开发板> "& C:\rock5t\tmp\x8-run1.ps1 -Name eme-edge -Probe 'C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe' -ProbeArgs '--user-data-dir=C:\rock5t\tmp\edge-eme --no-first-run --no-default-browser-check --allow-file-access-from-files --enable-logging --v=1 file:///C:/rock5t/tmp/eme/eme-caps.html' -HardTimeoutSec 120"
   ```

   约 60 s 时 Linkr 截一张。结果：`C:\rock5t\tmp\edge-eme\chrome_debug.log` 里有 `EME RESULT` 行；`org.w3.clearkey` 一行 `access=ok`；浏览器 GPU 进程没有崩溃行；截图是静止的结果页。`--allow-file-access-from-files` 不能省，原因见上面的 EME 能力页一节。时限到时浏览器被结束，内核日志会有进程退出拆除的驱逐钩子行 `pg resv evict hook: …`：槽上没有组时写 `no groups on CSG slots, nothing to suspend`，有组时写挂起离槽与留在槽上的组数（`… idle group(s) suspended off their slots …`）。驱逐钩子不杀组，这些行不算崩溃。`sched: group <n> on faulting VM <v>: FATAL_FAULT` 只由页错误路径写出（GPU 真访问了不可达的地址）；拆除时出现这一行，按[页表的排障](../../../kmd/memory/page-tables/troubleshooting.md)判是不是脱链之后仍有在途作业访问了预留区。

7. EME 页，Chrome：命令同上一步，程序换成 `C:\Program Files\Google\Chrome\Application\chrome.exe`，用户数据目录换成 `C:\rock5t\tmp\chrome-eme`。结果：判据同上一步；板上没有 Widevine 组件时记“没有 Widevine”，不算失败。

8. 读第二个口的 HDCP，连续运行 10 次：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 hdcp
   ```

   结果：10 次 `result=` 相同，且不是 `port-refused`；内核日志有 10 行 `hdcp probe`，没有访问检查的拒绝行；Linkr 截图仍是桌面。读数记进 [接收端 HDCP 能力探测的测试](../hdcp-sink-probe/testing.md)的验证记录。

9. 读第一个口一次，读前后各截一张 Linkr 图：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 hdcp -Port 0
   ```

   结果：两张截图都是桌面；内核日志没有 hdmi0 访问检查的拒绝行。读数按实际情况记录。

10. 4K60 下与 SCDC 守护同时读：先进 3840×2160@60（扩展模式，第二个口是主屏）：

    ```
    pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\display-topo.ps1 -Mode extend
    pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\display-mode.ps1 -Width 3840 -Height 2160 -Hz 60
    ```

    两个脚本随驱动包放在包根（`tools/build.ps1`）。`-Mode extend` 把第二个口设成主屏，`display-mode.ps1` 缺省改主屏的模式（`tools/board/display-topo.ps1`、`tools/board/display-mode.ps1`）。再运行 `gpudiag.ps1 link`、`gpudiag.ps1 hdcp` 3 次、等 5 s、再运行 `gpudiag.ps1 link`。结果：`link` 报告的守护重写次数不增长，SCDC 状态 `0x40` 低 4 位仍是 `0xF`。然后运行包根的 `display-topo.ps1 -Mode clone` 回到复制模式。

11. 再运行一次第 3 步的回归。结果：0 失败。

## 预期结果

每运行完一次验证，把实测结论记进验证记录表；过程与读数见各工具的 `testing.md`。硬件认证测试的三项 OPM 作业在第 2 轮（显示与呈现）运行，结果记进下面的验证记录表，名单是 HLK 测试名单的第 2 轮。

| 步骤 | 项 | 预期 |
|---|---|---|
| 2 | OPM 查询行 | 四个版本带接口名与 `no OPM certificate`；每次添加设备一行 `protected content:` |
| 2 | 接口 W 行 | 名表里的接口没有 `W ddi: QueryInterface` 行；名表外的接口每次查询一行 `W` |
| 3、11 | 回归 | `run-stage2-t4b.ps1` 0 失败，Linkr 截图是桌面 |
| 4 | OPM 探针 | `TEST opm_not_initialized PASS` |
| 5 | 受保护会话探针 | `TEST protsess_rejected PASS`，没有蓝屏 |
| 6、7 | EME 页 | 有 `EME RESULT` 行；`org.w3.clearkey` 一行 `access=ok`；GPU 进程没有崩溃行；截图是静止结果页 |
| 6、7 | PlayReady 与 Widevine 的硬件级 | `3000`、`hardware`、`HW_SECURE_ALL` 不可用（失败或降档）；除对照项 `org.w3.clearkey` 外，各 HDCP 版本的策略不是 `usable` |
| 8、9 | HDCP 读数 | 每口 `result=` 相同且不是 `port-refused`；各次截图都是桌面 |
| 10 | SCDC 守护 | 守护重写次数不增长，`0x40` 低 4 位仍是 `0xF` |

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-07 | 30.0.1106.2320 | 第 2、4～10 步符合预期。第 3、11 步按当时的命令没有运行：脚本缺必需参数 `-Package`，一启动就报错退出。命令改正后，在第 10 步恢复之后补跑一次回归：88 个通过，4 个失败。`fl11probe -tess` 的 `pass=6 fail=8`；`vkgfx` 的 `pass=6 fail=2`；一项判据过时：驱动写的是两个口都亮时按设计拒绝的那一行，判据的正则还要求行里有 `clone`。开机时第二个口有一条 `E disp.hdmi: port 1 link: hpd is low`：首次切到 4K60 后约 1.3 秒显示器撤销 HPD，约 0.6 秒后恢复，之后重新点亮。硬件认证测试的 OPM 作业还没有运行 |

硬件认证测试的 OPM 作业（`OPM - HDCP Test`、`OPM - Protocol Test`、`OPM - HDCP CSS DVD Test`）要 HLK 环境，写在 HLK 测试名单的第 2 轮（显示与呈现）；判据写在开发板判据之后，结果记进本表。初始化失败时 basic 档跳过、premium 档失败 `[网页: https://learn.microsoft.com/en-us/windows-hardware/test/hlk/testref/4af26016-316b-42aa-b6e3-fe587be066df]`。
