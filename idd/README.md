# 虚拟显示器驱动（rk3588idd）

本目录是虚拟显示器驱动 `rk3588idd` 的源码、构建脚本与开发板安装脚本：用 IddCx 向 Windows 报告 1～4 台虚拟显示器，把渲染适配器指定为 GPU，取到 dwm 合成后的帧后立即交还，不读回、不输出画面。

## 构建入口

- 单独构建：

  ```
  pwsh -NoProfile -File idd\build.ps1 [-Version a.b.c.d]
  ```

  结果：输出在 `idd\out\<时间>\`，末行为 `output: <目录>`。
- 随整包构建：`tools\build.ps1` 缺省以同一版本号调用本目录的 `build.ps1`，并把输出整体复制到驱动包的 `idd\` 目录；给 `-NoIdd` 才不带。
- 单元测试：

  ```
  pwsh -NoProfile -File idd\test\run.ps1
  ```

  结果：单测程序段的末两行是 `<n> checks, 0 failed` 与 `ALL PASSED`；其后两份脚本自测依次以 `PASS vmon-log: <n> checks`、`PASS vmon-config: <n> checks` 各接一行 `Logs: <临时目录>` 结束，整个输出的末行是后一份的 `Logs: <临时目录>`。
- 开发板安装：`install-idd.ps1`。参数、卸载与退出码见 [安装选项](../docs/virtual-display/config/install-options/README.md)的"单独安装与卸载"。

## docs 对应模块

| 模块 | 文档号 | 文档 |
|---|---|---|
| 内置虚拟显示器 | `VDP` | [内置虚拟显示器](../docs/virtual-display/README.md) |
| 虚拟显示器驱动 | `VDP-DRV` | [虚拟显示器驱动](../docs/virtual-display/driver/README.md) |
| 显示器报告 | `VDP-DRV-MON` | [显示器报告](../docs/virtual-display/driver/monitors/README.md) |
| 交换链处理 | `VDP-DRV-SWAP` | [交换链处理](../docs/virtual-display/driver/swapchain/README.md) |
| GPU 重启恢复与失败保护 | `VDP-DRV-RECOV` | [GPU 重启恢复与失败保护](../docs/virtual-display/driver/recovery/README.md) |
| 启用与配置 | `VDP-CFG` | [启用与配置](../docs/virtual-display/config/README.md) |
| 启用策略 | `VDP-CFG-POL` | [启用策略](../docs/virtual-display/config/policy/README.md) |
| 模式配置 | `VDP-CFG-MODE` | [模式配置](../docs/virtual-display/config/modes/README.md) |
| 运行时生效 | `VDP-CFG-APPLY` | [运行时生效](../docs/virtual-display/config/runtime-apply/README.md) |
| 安装选项 | `VDP-CFG-INST` | [安装选项](../docs/virtual-display/config/install-options/README.md) |

## 文件

| 文件 | 内容 |
|---|---|
| `rk3588idd.cpp` | 驱动源码：适配器与显示器、交换链处理线程、取帧与交还、失败保护。 |
| `idd_render_policy.h` | GPU 适配器更换时选择渲染适配器、判断取帧停滞、失败预算判定的纯函数。 |
| `idd_vmon_policy.h` | 虚拟显示器启用策略（`Presence` 状态机）、0xE03 查询打包 / 解析、轮询工作交接的纯函数。 |
| `idd_thread_stop.h` | 交换链处理线程的停止请求（手动复位事件，等待时优先于帧事件；记下第一个停止方）。 |
| `idd_swapchain_policy.h` | 交换链由谁删、让线程停下的一方能不能等它退出、离开中的显示器收不收新交换链：纯函数与线程和停止方之间的一次性裁决。 |
| `idd_edid.h` | 虚拟显示器模式配置（`Mode` 解析）、28 项模式表与填表计划、128 字节 EDID 生成的纯函数。 |
| `rk3588idd.inf`、`rk3588idd.vcxproj` | 安装信息；MSBuild 工程。 |
| `build.ps1` | 编译、签名并打包到 `idd\out\<时间>\`。 |
| `install-idd.ps1`、`uninstall-idd.ps1` | 在开发板上安装或覆盖升级；删除设备和驱动包。 |
| `vmon-config.ps1` | 开发板上改 `Presence`、`Count`、`Mode` 并等驱动生效；参数与 `RESULT` 行见[运行时生效](../docs/virtual-display/config/runtime-apply/README.md)的"板上脚本"。 |
| `ccd-topo.ps1` | 查询和切换显示拓扑（`query` / `idd` / `extend` / `internal`），见[显示器报告](../docs/virtual-display/driver/monitors/README.md)的"显示拓扑"。 |
| `vmon-log.ps1` | 开发板上只读取驱动日志：某个标记之后写入的行，或当前宿主最后一次 `D0_ENTRY` 起的行，并按台汇总；供开发板切片判定，用法与汇总行见[显示器报告的测试](../docs/virtual-display/driver/monitors/testing.md)的"开发板切片"。 |
| `test/` | 电脑上运行的单元测试与板上脚本的自测：`idd_render_policy_test.cpp`、`idd_vmon_policy_test.cpp`、`idd_edid_test.cpp`、`idd_swapchain_test.cpp`、`test-vmon-log.ps1`（输入在 `fixture/vmon-board/`，开发板实测的步骤输出与日志原行）、`test-vmon-identity.ps1`（虚拟显示器的 ContainerId 与连接器号只取自驱动的常量表）、`test-vmon-config.ps1`、`run.ps1`。 |

## 许可

`rk3588idd.cpp` 与 `rk3588idd.inf` 由微软 Windows-driver-samples 的 IddSampleDriver 删减改写而来，这两个文件按 MS-PL 发布，保留 `Copyright (c) Microsoft Corporation`，许可正文见仓库根目录的 `LICENSES/MS-PL.txt`。本目录其余文件按本项目的 MIT 许可发布。第三方清单见 `THIRD-PARTY-NOTICES.md`。
