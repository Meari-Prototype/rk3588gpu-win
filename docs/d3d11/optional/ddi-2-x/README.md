---
id: D11-OPT-DDI2X
title: WDDM 2.x 接口表
paths:
  - mesa:src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp
  - mesa:src/gallium/frontends/d3d10umd/Device.cpp
  - mesa:src/gallium/frontends/d3d10umd/Adapter.cpp
  - mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h
  - mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp
---
# WDDM 2.x 接口表

报告到 WDDM 2.6 的设备函数表，并按这些档建设备、回答新能力类型。

## 职责

- 负责：接口档缺省 26：`GetSupportedVersions` 在 10.x 与 11.1 之后追加 WDDM 1.3、2.0、2.1、2.2、2.6 五项，报 12 项；`RK_UMD_DDI` 取 `13`、`20`、`21`、`22`、`26` 时按该档截断，取 `111` 或命中两处 `rk_umd_ddi111.txt` 时只报 7 项。版本表的完整次序见[设备创建 › 接口版本表](../../../d3d-umd/loading/device-creation/reference.md)。
- 负责：建设备时按运行时给的接口选填哪一张设备函数表。2.0、2.1、2.2、2.6 四档的填表入口是 `DeviceFuncsWddm.cpp` 的 `FillDeviceFuncsWddm2_0`、`2_1`、`2_2`、`2_6`；每档先调前一档的入口填公共前部，再补新槽与换签名的入口。
- 负责：回答 WDDM 2.0 起的十二类能力（143、146、147、149、150、151、152、153、154、155、156、157）。类型 153 回答每个资源的 GPU 虚拟地址位数 40，类型 155 回答请求运行时缓存，其余见[设计](design.md)的"能力应答"。类型 156 必须回 `S_OK`。
- 负责：2.2、2.6 的核心层回调结构里本驱动用到的部分（`pfnSetErrorCb`）与着色器缓存的取值、存值、AddRef、Release 四个回调；2.6 的扫描输出查询回调留在结构里。
- 不负责：WDDM 1.3 一档的表与类型 136、137 的应答，归 [WDDM 1.3 接口表](../ddi-1-3/README.md)（`D11-OPT-DDI13`）。平铺资源 Tier 1 的上报与格式的 `TILED` 位归 [平铺池与平铺资源](../tiled-objects/README.md)（`D11-OPT-TILE`）。统一内存与默认资源映射归 [统一内存与默认资源映射](../uma-map-default/README.md)（`D11-OPT-UMA`）。运行时着色器缓存会话归 [运行时着色器缓存](../shader-cache/README.md)（`D11-OPT-CACHE`）。
- 依赖：`D3D-LOAD-D111`（D3D11.1 接口）。函数表的填报与接口版本协商按它已有的做法扩展。

## 怎么接

- 表结构：2.0 表在 1.3 表之后多 4 项、换 12 个签名；2.1、2.2、2.6 逐档在尾部追加 2、4、2 项，每档的重定位入口换成该档表的指针。填表顺序、桩的策略与 `static_assert` 见[设计](design.md)。
- 装加锁的转发：建设备的填表函数把实现填进运行时的表之后，`CreateDevice` 把整表拷进设备内的原表副本，再逐项换成取设备锁的转发。开关关或 `Flags` 带 `D3D11DDI_CREATEDEVICE_FLAG_SINGLETHREADED` 时不装，运行时得到的表与没有这套能力时逐项相同；每档的重定位入口收到新位置后，把原表副本拷过去再装一次转发。锁与转发的设计见[驱动命令列表与并发创建](../threading/design.md)。
- 新槽的回答：2.1 的两个同步令牌入口先交出此前的工作，再把令牌与本设备的渲染上下文交给运行时的回调；2.2 的 4 个着色器缓存入口已接上，类型 155 回 1；2.6 的两个扫描输出入口返回不支持。入口清单与日志行样见[接口](reference.md)。
- 建设备只在 D3D11.1 接口开关开着、接口档不低于请求的那一档时收 2.x 接口；接口档不够、开关关着或接口比 2.6 更高时写一行原因后拒绝。接口档缺省 26，三处关闭开关（`RK_UMD_DDI=111`、`C:\rock5t\rk_umd_ddi111.txt`、DLL 同目录的 `rk_umd_ddi111.txt`）命中时回到 111。
- DXGI 基础函数表：2.0 接口给 1.4 版，2.1 及更高的接口给 1.5 版，判法见 `UmdPolicy.h` 的 `DxgiTableFor`。四个新入口本阶段各有取舍，见[设计](design.md)。

## 代码位置

mesa 源码路径相对 `mesa/src/mesa-26.0.8/`。

| 文件 | 内容 |
|---|---|
| `src/gallium/frontends/d3d10umd/d3d11/DeviceFuncsWddm.cpp` | 四档表的填表、换签名入口的适配、2.1/2.2/2.6 新槽的实现与桩 |
| `src/gallium/frontends/d3d10umd/Device.cpp` | `CreateDevice` 的接口分派与选表、2.x 核心层回调的核对与使用、接口行与选表行的日志 |
| `src/gallium/frontends/d3d10umd/Adapter.cpp` | `GetCaps` 的 143～157 应答与 WDK 枚举值的 `static_assert` |
| `src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | 接口值常量、能力类型常量、`Wddm20CapsAnswer`、`DxgiTableFor` |
| `src/gallium/frontends/d3d10umd/DxgiFns.cpp` | DXGI 1.4 / 1.5 表的新入口与判法的 `static_assert` |

## 测试

编译期核对、单测、三架构构建、探针与电脑上的 `-swdll` 运行见[测试](testing.md)。

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[功能等级上报与格式](../../feature-level/README.md)（`D11-FL`）
被依赖：无
<!-- docs-tree:deps:end -->
