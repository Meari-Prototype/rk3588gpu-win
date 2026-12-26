---
id: D11-OPT-THRD
title: 驱动命令列表与并发创建
paths:
  - mesa:src/gallium/frontends/d3d10umd/common/ThreadPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/DeviceLock.h
  - mesa:src/gallium/frontends/d3d10umd/common/DeviceLock.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/DdiTable26.h
  - mesa:src/gallium/frontends/d3d10umd/common/gen_ddi_table.py
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeferredContext.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeferredContext.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DcRecord.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DcRecord.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DcMap.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/CommandList.h
  - mesa:src/gallium/frontends/d3d10umd/d3d11/CommandList.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
  - mesa:src/gallium/frontends/d3d10umd/video/VideoFuncs.cpp
  - mesa:src/gallium/frontends/d3d10umd/State.h
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/common/ThreadPolicy_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/DeviceLock_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeferredContext_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DcRecord_test.cpp
  - mesa:src/gallium/frontends/d3d10umd/d3d11/CommandList_test.cpp
---
# 驱动命令列表与并发创建

上报 `DriverConcurrentCreates` 与 `DriverCommandLists`，延迟上下文与命令列表由驱动建立；能力关闭时回到运行时模拟。

## 职责

- 负责：回答能力类型 128（`D3D11DDICAPS_THREADING`）。开关打开时返回 `0x5`，即 `D3D11DDICAPS_FREETHREADED` 与 `D3D11DDICAPS_COMMANDLISTS_BUILD_2`；关闭时返回 0。应用经 `CheckFeatureSupport(D3D11_FEATURE_THREADING)` 读到的 `DriverConcurrentCreates`、`DriverCommandLists` 随之分别为 `1/1` 或 `0/0`。
- 负责：给每个立即上下文设备一把可重入锁。能力上报之后，运行时的创建、打开与销毁入口可以在应用的多个线程上同时到达，同时另一个线程在立即上下文上绘制。本驱动把立即上下文的函数表、DXGI 基础函数表与视频函数表的入口换成加锁的转发，得到原实现的一份副本。
- 负责：延迟上下文的对象、函数表、上下文本地句柄与录制流。录制流记下延迟上下文上收到的命令，`FinishCommandList` 时交给命令列表对象。
- 负责：命令列表对象的建立、执行、嵌套、放弃与回收。执行时在立即上下文上把状态清回缺省、按录制流重放、再清回缺省。
- 负责：延迟上下文上的 `Map` 与 `Unmap`。只接受动态资源的 `WRITE_DISCARD` 与 `NO_OVERWRITE`，数据写在命令列表的内存里，`Unmap` 时记下整段快照，执行时写进立即上下文的资源。
- 不负责：应用侧的多线程调度。命令列表从缺省状态开始、执行前后各清一次状态由驱动按功能规格实现；运行时只负责调用次序与 `RestoreContextState` 的处理。
- 不负责：D3D10 设备。运行时不为 D3D10 设备建延迟上下文，本驱动也不建。

## 谁会调

- 应用的线程：能力报出之后，`ID3D11Device` 的创建、打开、销毁与 `CalcPrivate*` 入口可在任意线程同时到达。同一个立即上下文一次只有一个线程进来，同一个延迟上下文一次也只有一个线程。录制线程不取设备锁，与立即上下文的绘制线程并行。
- `FinishCommandList`：运行时在延迟上下文上调 `pfnCreateCommandList`，`hCommandList` 的内存由立即上下文的 `pfnCalcPrivateCommandListSize` 定大小。交出录制流之后，运行时关闭该延迟上下文的全部本地句柄，并销毁或回收该延迟上下文。
- `ExecuteCommandList`：运行时先保存立即上下文的状态，再调 `pfnCommandListExecute`。`RestoreContextState` 由运行时在执行之后处理，驱动接口里没有这个参数。开发板实测（驱动返回 0 的包，运行时模拟命令列表）：每次执行前运行时自己在立即上下文上把状态设空（`SetRenderTargets` 两次、`SetPredication`、`SetViewports`），随后重放列表里的命令；执行后 `FALSE` 停在空状态，`TRUE` 把原渲染目标与视口设回。能力上报之后，驱动在执行入口内自己前后各清一次状态，与运行时的清空重复，但不改变结果。
- 放弃：运行时调 `pfnAbandonCommandList`，随后逐个解绑并关闭本地句柄，销毁或回收延迟上下文；驱动报错引起的放弃之后应用还会继续录制。驱动在这一步丢弃录制流，上下文回到录制中，之后的解绑与录制正常收下。开发板实测：运行时建好延迟上下文后就调一次放弃。
- 能力返回 0 时，运行时不调上述 13 个槽位。开发板实测的日志里没有 `REJECT (… D3D11DDICAPS_THREADING=0 …)` 行，与这一点一致。

## 边界

| 不管什么 | 归谁 |
|---|---|
| DXGI 基础函数表的各入口实现 | [呈现与 DXGI](../../../d3d-umd/present/README.md)（`D3D-PRES`）；本模块只在这些入口上加设备锁 |
| 视频函数表的各入口实现 | [D3D11 视频接口](../../../video/d3d11-video/README.md)（`VID-D11V`）；本模块只加设备锁 |
| 运行时的串行化与命令列表模拟 | 运行时（`d3d11.dll`）；能力返回 0 时由它负责 |
| D3D10 设备的创建与绘制 | [D3D11.1 接口](../../../d3d-umd/loading/d3d11-1/README.md)（`D3D-LOAD-D111`）；D3D10 设备不建延迟上下文 |
| 按对象细分的锁与创建用的辅助上下文 | 本模块的[设计](design.md)"后续阶段"一节；本驱动用每设备一把锁 |
| 查询取数 | 立即上下文；`GetData` 不在延迟上下文的表里 |
| 平铺资源的映射与块布局 | [平铺映射与拷贝](../tile-mapping/README.md)（`D11-OPT-TMAP`）；本模块只负责在延迟上下文上录制这些命令 |

## 代码位置

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/common/ThreadPolicy.h` | 纯逻辑：能力字、开关的判定、句柄大小表、录制流的块分配、延迟上下文上 `Map` 的规则、延迟上下文的状态机 |
| `src/gallium/frontends/d3d10umd/common/DeviceLock.h` | 设备锁、锁守卫、加锁的转发、提交类入口的转发、重定位、安装条件 |
| `src/gallium/frontends/d3d10umd/common/DeviceLock.cpp` | 按接口档选表并安装转发、重定位、分摊处理回调的保存与调用、开关的读取 |
| `src/gallium/frontends/d3d10umd/common/DdiTable26.h` | 生成的成员表：178 个成员的名字、PFN 类型与分类 |
| `src/gallium/frontends/d3d10umd/common/gen_ddi_table.py` | 生成 `DdiTable26.h` 的脚本 |
| `src/gallium/frontends/d3d10umd/d3d11/DeferredContext.h` | 延迟上下文对象、本地句柄、按分类填表、五个立即上下文入口的声明、销毁本上下文与回收重建的表项 |
| `src/gallium/frontends/d3d10umd/d3d11/DeferredContext.cpp` | 延迟上下文的大小、建、回收重建（立即上下文一侧）与两次句柄大小轮询 |
| `src/gallium/frontends/d3d10umd/d3d11/DcRecord.h` | 录制流的块与记录格式、句柄换算、引用、记录布局与重放、`Map` 入口 |
| `src/gallium/frontends/d3d10umd/d3d11/DcRecord.cpp` | 引用的登记与释放、系统内存上传的源数据跨度、视频视图的引用 |
| `src/gallium/frontends/d3d10umd/d3d11/DcMap.cpp` | 延迟上下文上一次映射的子资源几何与拒绝原因 |
| `src/gallium/frontends/d3d10umd/d3d11/CommandList.h` | 命令列表对象与共享体、进程内的登记表、状态清空、执行、嵌套、回收、放弃 |
| `src/gallium/frontends/d3d10umd/d3d11/CommandList.cpp` | 立即上下文的两个入口：报私有区大小、执行命令列表 |
| `src/gallium/frontends/d3d10umd/Device.cpp` | 开关的读取（`d3d10umd_threading_enabled`）、13 个槽位的填法、锁的初始化与删除 |
| `src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp` | 2.x 各档表的重定位入口 |
| `src/gallium/frontends/d3d10umd/DxgiFns.cpp` | DXGI 基础函数表装转发 |
| `src/gallium/frontends/d3d10umd/video/VideoFuncs.cpp` | 视频函数表装转发 |
| `src/gallium/frontends/d3d10umd/State.h` | 设备里的锁、原实现副本与是否安装的标记 |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | 能力类型 128 的分支与 `CapsAnswerFitsDataSize` |
| `src/gallium/frontends/d3d10umd/common/ThreadPolicy_test.cpp` | 纯逻辑单测 |
| `src/gallium/frontends/d3d10umd/common/DeviceLock_test.cpp` | 成员表、装转发、锁、重定位、DXGI 与视频表、分摊回调的单测 |
| `src/gallium/frontends/d3d10umd/d3d11/DeferredContext_test.cpp` | 延迟上下文的表、本地句柄、句柄大小与桩的单测 |
| `src/gallium/frontends/d3d10umd/d3d11/DcRecord_test.cpp` | 录制、重放、引用、上传、平铺、`Map` 的单测 |
| `src/gallium/frontends/d3d10umd/d3d11/CommandList_test.cpp` | 执行序列、嵌套、回收、放弃、报码的单测 |

## 排障

| 现象 | 查什么 |
|---|---|
| 应用读到 `DriverConcurrentCreates=0`、`DriverCommandLists=0` | 开关的三处来源是否命中；日志 `D3D11DDICAPS_THREADING: 0x0 (switch off, source …)` 写的是哪一处 |
| 建设备后没有装转发的日志行 | 建设备时 `Flags` 是否带 `0x10`（单线程设备）；日志 `device lock not installed (… single-threaded flag set)` |
| 日志出现 `REJECT (… D3D11DDICAPS_THREADING=0 …)` | 能力返回 0 时 13 个槽位之一被调；说明开关关着，或运行时没有收到能力 |
| 延迟上下文上的 `Map` 返回失败 | 资源是否是动态；映射类型是否是 `4`（`WRITE_DISCARD`）或 `5`（`NO_OVERWRITE`）；`NO_OVERWRITE` 之前同一子资源是否 `WRITE_DISCARD` 过；日志的 `reason` 写 `not-dynamic`、`map-type` 或 `no-overwrite-before-discard` |
| 执行命令列表后画面停在清屏色 | 交出列表时延迟上下文是否处于录制中；日志 `state=finished: only a recording deferred context records`；`hCommandList` 是否登记过 |
| 日志出现 `not a command list created on this immediate context` | 执行入口收到的句柄不是立即上下文的私有区；驱动按空列表执行，只做前后两次清空 |
| 设备移除 | 命令列表的入口只允许报 `E_OUTOFMEMORY` 与 `D3DDDIERR_DEVICEREMOVED`；本驱动没有设备移除的来源，只报 `E_OUTOFMEMORY` |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [README.md](README.md)：本模块。
- [design.md](design.md)：锁的范围、延迟上下文的表、录制格式、`Map` 切片、命令列表与生成脚本。
- [reference.md](reference.md)：能力位、句柄大小、开关、日志行与错误码。
- [testing.md](testing.md)：单测、探针的十二项与开发板判据。
