# 安全策略

[English](SECURITY.en.md)

## 维护者

`rk3588gpu-win` 由 Meari（@Meari-Prototype）维护，维护者同时是安全联系人。

## 报告漏洞

请经 GitHub 的私密漏洞报告渠道提交：https://github.com/Meari-Prototype/rk3588gpu-win/security/advisories/new

安全问题请勿公开提交 issue。

## 范围

- 本仓库自己的代码（`driver/`、`common/`、`idd/`、`umdfwd/`、`mft/`、`hdmirx/`、`hdmirxaud/`、`usbc/`、`regpeek/`、`acpi/`、`tools/`）。
- Mesa 派生仓库里本项目的改动（`rk3588gpu-mesa`，https://github.com/Meari-Prototype/rk3588gpu-mesa）。
- 上游 Mesa 代码、Arm Mali CSF 固件（`firmware/mali_csffw.bin`）与 Windows 本身不在范围内，这些组件的漏洞请报告给各自的上游（Mesa、Arm、微软）。

## 支持的版本

只支持最新的发布版本。
