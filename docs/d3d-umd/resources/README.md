---
id: D3D-RES
title: 资源与格式
paths: []
---
# 资源与格式

本中模块管 D3D 资源从创建到销毁的全过程。四个小模块按资源的一生分工：[资源与上传](resources-upload/README.md)（`D3D-RES-UPLD`）管创建、映射、上传与拷贝；[格式能力](formats/README.md)（`D3D-RES-FMT`）管格式翻译与能力问答；[跨进程共享资源](shared-resources/README.md)（`D3D-RES-SHR`）管两种句柄与跨进程同步；[显存让出与收回](offer-reclaim/README.md)（`D3D-RES-OFFER`）管暂时不用的显存。

## 一次资源调用经过的小模块

1. 建资源：`CreateResource` 把 DDI 参数翻成 `pipe_resource` 模板；纹理先向屏查询格式支持，翻不出的格式直接拒。
2. 分配：带 `SHARED`、`BIND_PRESENT` 或主表面标记的单 mip 单层 2D 纹理采用前端自建分配，其余经 `screen->resource_create`。判据与退回见[资源与上传 › 两条分配路线](resources-upload/design.md#D3D-RES-UPLD-CREAT%20建资源)。
3. 布局：panfrost 按格式与绑定选线性、AFBC 或 16x16 平铺；共享与主表面资源恒线性。见[panfrost 的布局选择](resources-upload/design.md#D3D-RES-UPLD-TILE%20panfrost%20的布局选择)。
4. CPU 访问：映射、上传与 CPU 拷贝按布局进行；共享资源的四个 CPU 入口先做时间线屏障，等生产端画完。见[跨进程同步](shared-resources/design.md#D3D-RES-SHR-SYNC%20跨进程同步)。
5. 拷贝与解析：拷贝只调驱动的 `resource_copy_region`；解析经 GPU blit。见[拷贝与解析入口](resources-upload/design.md#D3D-RES-UPLD-COPY%20拷贝与解析入口)。
6. 销毁：去映射、摘视图，共享资源先 flush，再按归属放分配。见[上传与销毁](resources-upload/design.md#D3D-RES-UPLD-UPTD%20上传与销毁)。
7. 让出与收回：BO 缓存闲置的 BO 让给 VidMm，用前收回；应用级让出经 DXGI 入口到资源级再到 BO 级。五个微模块的分工见[显存让出与收回的设计](offer-reclaim/design.md)。

## 四个小模块共用的数据与规则

| 共用项 | 内容 | 写在哪 |
|---|---|---|
| 资源对象 | `Resource`（`State.h`）存格式、子资源数、`pipe_resource`、每子资源的映射槽、共享标记与 KMT 分配句柄。四个小模块都从它拿答案 | [资源与上传 › 数据归属](resources-upload/design.md#数据归属) |
| 格式一条链 | 翻译只经 `FormatTranslate` 一处，能力问答、建资源闸与视图都用它的答案；支持与否由屏的 `is_format_supported` 定，翻译不查后端支持 | [格式能力 › 概述](formats/design.md#概述) |
| 采样数口径 | 建资源 `nr_samples` 与 `nr_storage_samples` 同值；采样档按格式族取交集；多重采样资源不经共享分配。支持范围见[多重采样](../pipeline/msaa/README.md)（`D3D-PIPE-MSAA`） | [资源与上传 › 建资源](resources-upload/design.md#D3D-RES-UPLD-CREAT%20建资源)、[采样档](formats/design.md#采样档) |
| 分配属主与分配日志 | 建、开、毁资源时在 BO 上设与清属主，供 D3D 运行时的分配日志把资源对到分配。事件的格式见 [D3D 运行时 › 用户态驱动的分配日志](../../external/d3d-runtime/README.md#用户态驱动的分配日志) | [资源与上传 › 上传与销毁](resources-upload/design.md#D3D-RES-UPLD-UPTD%20上传与销毁) |
| 两级私有数据 | 创建方写的 `RKG_SURF_PRIV` 与 `RKG_ALLOC_PRIV2`，打开方与 kmod 各自读一份 | [跨进程共享资源 › 建共享资源](shared-resources/design.md#D3D-RES-SHR-CREAT%20建共享资源) |
| kmod 一侧 | 显存分配、导入、`Lock2` 与 `Unlock2` 的实现归[设备与显存](../../umd-common/kmod-win/device-memory/README.md)（`UMC-KMOD-DEV`），本模块只写调用了什么 | — |

## 下级模块

<!-- docs-tree:begin -->
- [资源与上传](resources-upload/README.md)（`D3D-RES-UPLD`）：缓冲和纹理的创建、映射、上传和拷贝，含非阻塞映射；合格的 2D 拷贝走 GPU；CPU 映射不了的资源交驱动的拷贝与暂存映射处理，前端不另选路。
- [格式能力](formats/README.md)（`D3D-RES-FMT`）：按 D3D 的规定报告各格式的渲染、混合和采样能力。
- [跨进程共享资源](shared-resources/README.md)（`D3D-RES-SHR`）：支持旧式和 NT 共享句柄与扩展资源共享（多 mip、多层与扩展格式），打开方校验资源描述并按创建方还原资源类型。
- [显存让出与收回](offer-reclaim/README.md)（`D3D-RES-OFFER`）：程序让出暂时不用的资源，系统可以回收其显存。
<!-- docs-tree:end -->
