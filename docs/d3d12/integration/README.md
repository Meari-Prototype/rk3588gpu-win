---
id: D12-INTG
title: 系统集成与诊断
paths: []
---
# 系统集成与诊断

本模块管驱动与系统接触的部分：多架构 DLL 与打包、设备移除后的行为、ETW 分配日志与标记能力的回答、DRED 的页错误信息、抓帧与回放工具要的三项驱动支持、缺省开放与等级回退。

D3D12 进程按系统的 `Microsoft-Windows-D3DUmdLogging` 报告带属主的分配日志；批量标记报告不支持；着色器注释入口交出管线状态各段的散列、统计与反汇编；应用特定驱动状态交出固定数据块并按回放工具交回的数据块回答采用或忽略；按 GPU 地址重建的能力报 0。

共用数据：设备移除与 DRED 以[队列与同步](../queues/README.md)的队列、栅栏与[内存与缓冲资源](../memory/README.md)的分配为准；缺省开放与等级回退和[加载与设备](../loading/README.md)的开关与放行共用放行判定。

边界：DDI 与能力回答、日志归[加载与设备](../loading/README.md)。

## 下级模块

<!-- docs-tree:begin -->
- [x64 与 x86](multi-arch/README.md)（`D12-INTG-ARCH`）：x86 的 D3D12 DLL：DDI 入口的调用约定、32 位句柄与结构、x86 单测、驱动包与 INF 的 32 位一项、安装核对与 x86 探针；x64 一侧在开发板上与 ARM64 对照。x64 DLL、转发 DLL 的 x64 视图与打包已由构建与装载模块完成。
- [设备移除与恢复](device-removed/README.md)（`D12-INTG-RMVD`）：GPU 复位后报设备移除；移除后队列与栅栏的行为。
- [ETW 与 PIX 标记](etw-markers/README.md)（`D12-INTG-ETW`）：SetMarker 与批量标记；D3D12 分配的 ETW 事件。
- [DRED 与页错误信息](dred/README.md)（`D12-INTG-DRED`）：自动面包屑依赖的立即写入；页错误时的分配信息。
- [缺省开放与等级回退](enablement/README.md)（`D12-INTG-ENBL`）：缺省打开 D3D12（放在阶段 2 末）；功能等级上限的回退开关。
- [抓帧与回放的驱动支持](capture-replay/README.md)（`D12-INTG-TOOL`）：着色器注释、应用特定驱动状态、按 GPU 地址重建。
<!-- docs-tree:end -->
