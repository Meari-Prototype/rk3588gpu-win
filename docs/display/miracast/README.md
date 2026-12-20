---
id: DSP-MIRA
title: Miracast 无线投屏
paths: []
---
# Miracast 无线投屏

本模块说明开发板经 Windows 自带的 Miracast 栈把桌面投到无线接收端时，系统、GPU 驱动与 Wi-Fi 驱动各自负责什么，以及要补的工作。

## 职责

- 负责：确认系统自带的 Miracast 栈在本 GPU 驱动上可用；列出 Wi-Fi 驱动要补的 Wi-Fi Direct 功能与联调判据；规定投屏的开发板判据与测试用的接收端。
- 不负责：硬件 H.264 编码器，归[硬件编码](../../video/encode/README.md)（`VID-ENC`）；内核侧呈现的各条路径，归[内核侧呈现](../present/README.md)（`DSP-PRES`）。
- 不负责：Wi-Fi 驱动本身的实现。Wi-Fi 驱动是另一个项目（`rtw89-win`，WiFiCx 客户端驱动），本模块只写对它的要求与判据。

## 结论

- 本 GPU 驱动不需要为投屏做任何改动。Windows 10 起系统自带 Miracast 栈，适用于任何 GPU，微软要求驱动不再自写 Miracast 栈 `[网页: https://learn.microsoft.com/en-us/windows-hardware/drivers/display/wireless-displays--miracast-]`。系统栈要求 WDDM 2.0 或更高的显示驱动 `[网页: https://learn.microsoft.com/en-us/windows-hardware/Design/device-experiences/wireless-projection-pc-manufacturers]`，本驱动报告的接口版本满足这一条。
- 微软对整机厂商把硬件 H.264 编码列为必需项（同一网页的清单）。本驱动的硬件编码器在[硬件编码](../../video/encode/README.md)中实现；在它完成之前，系统栈能否用系统自带的软件编码器投屏，未确认，由开发板判定（[系统 Miracast 栈的接入](inbox-stack/README.md)）。
- Wi-Fi 一侧不满足投屏：开发板现装的 Wi-Fi 驱动只实现了移动热点要的 Wi-Fi Direct 组主，没有 P2P 设备发现、P2P 动作帧与客户端角色，系统因此搜不到任何接收端。
- 开发板当前的 Wi-Fi 网卡在、未连接（`Get-NetAdapter` 的 `WLAN` 不再为 `Not Present`），系统可以读出"无线显示"的判定。网卡曾因崩溃循环保护被 GPU 驱动测试中的整机复位触发而不在。

## 投屏流程与分工

| 步骤 | 系统 | GPU 驱动 | Wi-Fi 驱动 |
|---|---|---|---|
| 发现接收端 | 下发 Wi-Fi Direct 发现任务，按 Wi-Fi Display 元素筛出接收端，显示在"投放"列表中 | 无 | 在社交信道上交替监听与搜索，发送与回答带 P2P 元素的探测帧，上报发现的设备 |
| 建立连接 | 决定配置发现、组主协商或邀请的内容；运行 WPS 注册与四次握手 | 无 | 收发 P2P 公共动作帧；以组主或客户端加入 P2P 组 |
| 会话 | RTSP 会话（能力协商、分辨率、帧率）；可选的用户输入回传 | 无 | 数据通路 |
| 取帧 | 为投屏显示器合成桌面并取出每一帧 | 执行 dwm 与应用的渲染、呈现与拷贝，与不投屏时相同 | 无 |
| 编码 | 经 Media Foundation 的 H.264 编码器编码 | 提供硬件编码器（在硬件编码中实现）；没有时由系统决定能否用软件编码器 | 无 |
| 传输 | RTP 码流 | 无 | P2P 组的数据面，或经现有网络（有线或 Wi-Fi 站点） |

依据与细节见下级模块的 `platform.md`。

## 两条传输路径

| 路径 | 条件 | 对 Wi-Fi 驱动的要求 |
|---|---|---|
| Wi-Fi Direct | 所有 Miracast 接收端 | 发现、动作帧、组主与客户端两种角色、与站点并发 |
| 经现有网络（MS-MICE） | 接收端支持，例如带"无线显示器"可选功能的 Windows 电脑；源端经以太网或安全的 Wi-Fi 连在同一网络 | 只要发现：接收端在信标与探测响应里宣告该能力，码流经现有网络传输 `[网页: https://learn.microsoft.com/en-us/windows-hardware/Design/device-experiences/wireless-projection-implementing-over-existing-network]` |

经现有网络的路径只要求 Wi-Fi 一侧完成发现，因此它是开发板上最早能检查取帧与编码的路径。

## 下级模块怎样配合

| 下级模块 | 所在项目 | 做什么 |
|---|---|---|
| 系统 Miracast 栈的接入 | GPU 驱动 | 读出系统对显卡一侧的判定与编码方式；投屏会话的开发板判据；取帧与编码路径上出现的 GPU 驱动问题 |

接收端用一台装"无线显示器"可选功能的 Windows 电脑：投屏画面由电脑上的脚本截图判读，开发板一侧由 Linkr 截图与日志判读，不需要有人持续查看屏幕。规定见[系统 Miracast 栈的接入的设计](inbox-stack/design.md#开发板判据与接收端)。

## 下级模块

<!-- docs-tree:begin -->
- [系统 Miracast 栈的接入](inbox-stack/README.md)（`DSP-MIRA-STACK`）：Windows 自带的 Miracast 栈在本驱动上可用：系统认出显卡一侧支持，取帧、H.264 编码与投屏会话运行通过；有硬件编码器后改用硬件编码。
<!-- docs-tree:end -->

## 本目录的文件

- [README.md](README.md)：本模块的结论、流程与分工、两条传输路径。

## 术语

| 术语 | 含义 |
|---|---|
| Miracast | Wi-Fi 联盟的无线显示认证名，协议规范名为 Wi-Fi Display。源端把屏幕编码成 H.264 码流，经 RTSP 会话发给接收端 |
| Wi-Fi Direct（P2P） | 两台设备不经接入点直接组网的协议。组建立后一方是组主（GO），其余是客户端 |
| Wi-Fi Display 元素 | 带在探测帧与 P2P 动作帧里的厂商元素，宣告设备是 Miracast 源端还是接收端及其能力 |
| 社交信道 | 2.4 GHz 的信道 1、6、11。P2P 设备在其中之一监听，搜索时依次在三个信道上发探测请求 |
| MS-MICE | 微软的"经现有网络投屏"协议：发现仍用 Wi-Fi Direct，码流经现有网络传输 |
