# DDC/CI 的测试

本文件写 DDC/CI 的主机单测、公共自测与开发板判据第 8 步的步骤。接口合同见 [reference.md](reference.md)，切换序列与错误码见 [design.md](design.md)。

## 主机单测

纯函数在 `driver/dispout_ddcci.h`，用例在 `test/hosttest_ddcci.c`，由 `test/run-disp.ps1` 编译运行。

```
pwsh -NoProfile -File test\run-disp.ps1
```

判据：`SELFTEST-DISP: PASS`，`hosttest_ddcci: 52 ok, 0 FAIL`，`hosttest_disp`、`edid_test`、`hosttest_mpo`、`hosttest_ctm` 也全过。

| 节 | 输入 | 核对 |
|---|---|---|
| DSP-MON-DDCCI target | 0、1、2、`0xFFFFFFFF` | 只有 0 与 1 放行 |
| DSP-MON-DDCCI address | 0x6E（开发板实测，写 DDI）、0x6F、0x37；EDID、段指针、HDCP、SCDC 的七位与八位写法（0x50、0xA0、0xA1、0x30、0x60、0x3A、0x74、0x75、0x54、0xA8）；0x1B、0x6D、0x70、0x00、0x7F、0x80、0xDC、0xFFFFFFFF | 只有 0x6E、0x6F、0x37 受理，且都换成总线地址 0x37 |
| DSP-MON-DDCCI length | 0、1、32、64、65（写与读各一遍） | 写 1～64、读 0～64 |
| DSP-MON-DDCCI bits | 能力串请求 `51 83 F3 00 00 21`；地址参数 0x6E、0x6F 经换算后的地址字节 | 56 位与逐位期望一致；校验和使全部字节异或为 0；缓冲不够回 0；地址参数 0x6E 的写序列与总线地址 0x37 的相同，0x6F 在读方向得地址字节 0x6F |
| DSP-MON-DDCCI ack | 全应答、地址缺失、第一个数据字节缺失、末字节缺失、空指针 | 返回字节序号或全部应答 |
| DSP-MON-DDCCI device length | 第二字节 0x80、0x85、0xFF | 总字节数 = 低七位 + 3 |
| DSP-MON-DDCCI read end | 自报总长 35、71（超过 64 字节缓冲）、130、3；定长 1 与 2 字节 | 只有最后一个字节送 NACK；超过缓冲时读到自报的最后一个字节才送 NACK |
| DSP-MON-DDCCI bus clear | SDA 起始为高；第 1～10 个脉冲之后放开 | 起始为高不发脉冲；1～9 个脉冲内放开判放开，10 个及以上判拉住 |

接口接入本身没有主机单测：`RkgDxgkQueryInterface` 在 `driver/ddi.c`，依赖 WDK 的 `QUERY_INTERFACE` 与适配器上下文，由内核编译与开发板上的查询日志核对。`driver/qiname.h` 的名表由 `test/hosttest_core.c` 的 `DSP-PROT-OPM qiname` 覆盖（`hosttest_core: 5161 ok, 0 FAIL`，其中 `DSP-PROT-OPM qiname 212 passed`）。

## 公共自测

| 编号 | 命令 | 判据 |
|---|---|---|
| 1 | `pwsh -NoProfile -File test\run-disp.ps1` | `SELFTEST-DISP: PASS`；`hosttest_ddcci: 52 ok, 0 FAIL`；其余程序 0 失败，条数不少于开工基线 |
| 2 | `pwsh -NoProfile -File test\run-core.ps1` | `SELFTEST-CORE: PASS`；`DSP-PROT-OPM qiname` 通过（名表修改过，必须重新运行） |
| 3 | `pwsh -NoProfile -File test\compile-kernel-one.ps1 driver\ddi.c driver\dispout_ddcci.c`；提交前 `pwsh -NoProfile -File tools\build.ps1` | 单文件 0 警告；正式构建 `SELFTEST: PASS`，两个变体 0 错误 0 警告 |
| 10 | `pwsh -NoProfile -File tools\board\ddcci.ps1 -h` | 帮助完整，退出码 0；电脑上不调显示器配置接口 |

## 开发板判据第 8 步

前置：驱动包已装、两个口各接一台显示器、会话 1 有控制台用户登录。全程只读，不设 VCP，不建窗口，没有可见画面。

1. 把 `tools\board\ddcci.ps1` 放到板上（脚本不在 `tools\build.ps1` 的板脚本打包清单里，需手工复制到 `C:\rock5t\tmp\`）。
2. 在会话 1 运行：

   ```
   pwsh -NoProfile -File C:\rock5t\tmp\ddcci.ps1
   ```

   经 ssh 从会话 0 运行时，脚本按 `display-mode.ps1` 的做法建一次性交互计划任务，把 `-Session1` 那次输出原样打印；控制台没人登录时退 2。
3. 每台显示器一行英文，例如：

   ```
   monitor "Pixio PX277": caps_len=214 caps="(prot(monitor)type(lcd)model(...)" vcp10_current=50 vcp10_max=100
   ```

   能力串读失败写 `caps_error=<Win32 错误码>`，VCP 0x10 读失败写 `vcp10_error=<Win32 错误码>`；末行 `RESULT monitors=<n> caps_ok=<n> vcp_ok=<n> failed=<n>`。
4. 判据：
   - 每台显示器一行；返回能力串的显示器，能力串以 `(` 开头。
   - 内核日志有对应端口的 `disp.ddcci:` 事务行，形如 `port 1 addr 0x6e (bus address 0x37) write len 6 ok (…)`；不支持 DDC/CI 的显示器，脚本行写 Win32 错误码，内核日志写出端口、地址、方向、长度与在第几个字节未收到应答，例如 `port 0 addr 0x6e write len 6 failed at byte 0: the address byte 0x6e (bus address 0x37, write) was not acknowledged (status 0xc01e0581, …)`。
   - 没有 `the address is not MCCS` 行；系统送来的地址参数若出现该行，按行里的 `addr` 取值核对 [design.md](design.md) 的"地址参数"一节。
   - 接口查询日志有 `ddi: QueryInterface {2564aa4f-dddb-4495-b497-6ad4a84163d7} (I2C) version 1 size 48 uid 0x0 -> 0x00000000`（系统取第 2 版时 GUID 与名字换成 `15cca904-...`、`I2C v2`、`version 2 size 56`）。
5. 之后重启 GPU 设备一次，判两个口的 EDID 读取与校验通过、纯色判读通过（引脚已切回）。

## 脚本输出的判读

- `caps_len` 是 `GetCapabilitiesStringLength` 给的字符数（含结尾 NUL）；`caps` 是去掉结尾 NUL 后的前 60 个字符，换行、制表与控制字符换成空格，双引号换成单引号，保证一台显示器只占一行。
- `vcp10_current` 与 `vcp10_max` 是 VCP 0x10（亮度）的当前值与最大值；脚本只调 `GetVCPFeatureAndVCPFeatureReply`，不调 `SetVCPFeature`。
- `RESULT` 的 `failed` 是能力串与 VCP 两项失败次数之和；非 0 时脚本退 3。
- 退出码：0 = 每台的两次查询都读到；1 = `EnumDisplayMonitors` 失败；2 = 这个会话里没有显示器或会话 1 不可用；3 = 有查询失败；4 = 用法错误。
