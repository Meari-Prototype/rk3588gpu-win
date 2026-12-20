# 接收端 HDCP 能力探测的测试

本模块读的是显示器 HDCP 接收端的三个状态字节，判定只依赖读到的字节组合。因此，解码与结果码放进主机单测直接覆盖的纯函数。本文件写单测怎样运行、在开发板上怎样判，以及验证记录。接口与日志行的格式见 [reference.md](reference.md)。

## 单元测试

```
pwsh -NoProfile -File test\run-disp.ps1
```

结果：`0 FAIL`。覆盖本模块的一组：

| 用例组 | 覆盖什么 |
|---|---|
| D65 解码 | Bksv 的 1 的个数与 HDCP 1.x 判定：`0F 0F 0F 0F 0F`（20 个 1，支持）、`FF FF FF FF FF`（40 个，不支持）、全 0、`0F 0F 0F 0F 0E`（19 个）；Bcaps `0x40`、`0x80`、`0x60` 的中继器与 FIFO 位；HDCP2Version `0x04`、`0x00`、`0xFF`（bit2 置位按支持判，原值报告）与没读到的“未知”档 |
| D65 结果码 | 八个结果码逐个覆盖：读到的字节组合与失败原因各归各的码 |
| D57 I2CM 配置 | 从机地址换成 `0x3A` 时 `I2CM_INTERFACE_CONTROL0` 只改从机地址、字节地址与读写字段；原值用开发板实测的 `0x0007FA00` |

纯函数在 `driver/dispout_calc.c` 末尾的 `RkgDispCalcHdcp*`，测试在 `test/hosttest_disp.c` 的 D65、D57 两组。

限制：单测用构造值。开发板上的 `ksv-ones`、`bcaps`、`hdcp2ver`、`result` 记在下面的验证记录，两台显示器的读数汇总在 [platform.md](platform.md) 的开发板实测值一节。

## 开发板测试

前提：驱动包已装，开机时是复制模式、第一个口接 Linkr（远程通道）、第二个口接显示器；管理员 PowerShell。可见画面只有桌面；探测一次约 3 ms，显示器不应答时约 30 ms。第二个口另有吸收传输：一次探测多约 1.5 ms，不应答时约 35 ms。

读回旧字节的特征：I2CM 软复位之后的第一笔没被吸收时，`bcaps` 等于前一笔 DDC 读的末字节，并随前一笔变。连续探测时前一笔是上一次的 `hdcp2ver`，10 次读数相同也可能都是旧字节。判读要与第 3 步对照：第 3 步的前一笔是守护读的 SCDC。

1. 读第二个口，连续运行 10 次：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 hdcp
   ```

   结果：每行 `hdcp port=1 result=...`。判 10 次 `result=` 相同，且不是 `port-refused`；运行期间的内核日志有 10 行 `hdcp probe`、没有访问检查的拒绝行；画面仍是桌面。把 `result`、`hdcp14`、`ksv-ones`、`repeater`、`bcaps`、`hdcp22`、`hdcp2ver` 记进下面的验证记录。

2. 读第一个口一次，读前后各截一张屏幕：

   ```
   pwsh -NoProfile -File C:\rock5t\gpu\tools\gpudiag.ps1 hdcp -Port 0
   ```

   结果：一行 `hdcp port=0 result=...`；两张截图都是桌面；内核日志没有 hdmi0 访问检查的拒绝行（探测不加新偏移，规则与读 EDID 相同）。读数按实际情况记录。

3. 4K60 下与 SCDC 守护同时读：先进 3840×2160@60（扩展模式，第二个口是主屏）：

   ```
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\display-topo.ps1 -Mode extend
   pwsh -NoProfile -File C:\rock5t\drivers\rk3588gpu\<版本>\display-mode.ps1 -Width 3840 -Height 2160 -Hz 60
   ```

   两个脚本随驱动包放在包根（`tools/build.ps1`）。`-Mode extend` 把第二个口设成主屏，`display-mode.ps1` 缺省改主屏的模式（`tools/board/display-topo.ps1`、`tools/board/display-mode.ps1`）。再运行 `gpudiag.ps1 link`、`gpudiag.ps1 hdcp` 3 次、等 5 s、再运行 `gpudiag.ps1 link`。判：`link` 报告的守护重写次数（`restores`）不增长，`scdc40` 低 4 位仍是 `0xF`——探测与守护共用本口的 DDC 锁，互相排队但互不破坏。另判 3 次 `hdcp` 的 `bcaps` 与第 1 步相同：不同且等于 `link` 里的某个 SCDC 读数时，是读回了旧字节。

`result` 不是 `ok` 时的读法：`no-hdcp-port` = 这台显示器没有 HDCP 接收端（判定依据见 [design.md 的结果判定](design.md#结果判定)）；`partial`、`ddc-timeout`、`hpd-low` 是读的过程出了事，重试一次并回收内核日志；`port-refused` 只会出现在第一个口，查开关 `FirstPortModeset` 的取值（见 [注册表开关](../../../kmd/diagnostics/registry/reference.md)）。

## 验证记录

| 日期 | 驱动包 | 口 | result | hdcp14 | ksv-ones | repeater | bcaps | hdcp22 | hdcp2ver | 结论 |
|---|---|---|---|---|---|---|---|---|---|---|
| 2026-11-07 | 30.0.1106.2320 | 1（Pixio，复制模式 1080p60） | ok | yes | 20 | no | 0x80 | yes | 0x04 | 连续 10 次读数相同，`nacks=0`、`timeouts=0`，0～5 ms。`bcaps` 与上一次的 `hdcp2ver` 不同，不是旧字节。内核日志 10 行 `hdcp probe`，没有拒绝行。截图是桌面 |
| 2026-11-07 | 30.0.1106.2320 | 1（Pixio，扩展模式 4K60） | ok | yes | 20 | no | 0x80 | yes | 0x04 | 与 SCDC 守护同时读 3 次，`bcaps` 仍是 `0x80`。前后两次 `link` 的 `writes` 都是 7，`fails` 与 `restores` 都是 0，`scdc40` 都是 `0x4f`，低 4 位是 `0xF` |
| 2026-11-07 | 30.0.1106.2320 | 0（Linkr，复制模式 1080p60） | ok | yes | 20 | yes | 0xd8 | no | 0xd8 | 读 1 次，`nacks=6`、`timeouts=0`、92 ms。读前读后两张截图都是桌面，没有 hdmi0 访问检查的拒绝行。`bcaps` 与 `hdcp2ver` 是同一个值，只读 1 次无法判断其中是否有旧字节 |
