# 设备探测的设计

- 文档号：`CMP-RCL-PROBE`。

本文件写 pipe-loader 的 WDDM 后端怎样探测设备、建屏、报告设备属性，建成的屏怎样回答 LUID 与节点掩码的查询，以及相关设计选择与依赖原因。

## 概述

rusticl 按驱动名取设备、建屏。WDDM 后端为每个本驱动的适配器建一个 `pipe_loader_device`，设备类型是平台设备，kmod 设备建好后传给 gallium panfrost 建屏。

## 探测流程

1. `pipe_loader_probe` 按 `backends[]` 的顺序调各后端，WDDM 后端在 DRM 之后、软件设备之前。硬件设备因此排在 llvmpipe 前面。
2. `pipe_loader_wddm_probe` 调 `pan_wddm_kmod_enumerate_adapters`。这个入口只报告本驱动的适配器：它逐个发 `QueryAdapterInfo` 的 `UMDRIVERPRIVATE`，识别应答头的 magic `QKGR`（见 `pan_wddm_kmod.h`）。
3. 每个 LUID 调 `pan_wddm_kmod_dev_create(luid, 0, NULL)`：第三个参数为空表示用缺省分配器，第二个参数 0 表示不置标志。
4. 建成设备后分配 `struct pipe_loader_device` 的派生结构，填 `driver_name`、`type`、`ops`，放进调用方的数组。
5. `pipe_loader_probe` 的第一次调用（`devs` 为空、`ndev` 为 0）只查询个数。这一趟只数适配器、不建 kmod 设备，因此返回的个数是上限：无法创建的适配器也计入，调用方按空槽位跳过。

## 设备属性

| 属性 | 取值 | 说明 |
|---|---|---|
| 驱动名 | `panfrost` | rusticl 按这个名字查 `RUSTICL_ENABLE` 名单；名单键与它不一致就一台设备也不启用（见 `pipe_loader_wddm.h`） |
| 设备类型 | `PIPE_LOADER_DEVICE_PLATFORM` | 适配器没有 PCI 地址，只有 LUID；`u.pci` 的厂商号与芯片号不填 |
| 设备数 | 每个本驱动适配器一台 | 普通变体的驱动包装成显示类的 render-only 适配器；只计算变体装成 MCDM 的 compute-only 适配器（设备类 `ComputeAccelerator`）。枚举时含 `IncludeComputeOnly`，两种适配器都枚举得到 |

rusticl 侧缺省启用 panfrost 的条件是构建选项点名加 `cfg(windows)`：`-Dgallium-rusticl-enable-drivers` 的取值里有 `panfrost` 时才进缺省名单，Linux 缺省取值是 `['auto']`，行为不变（见 `mesa/pipe/device.rs` 与 `meson.options`）。ARM64 档在 `mesa/build-opencl.ps1` 里点名加它。

## LUID 与节点掩码的查询

`cl_khr_device_uuid` 的五项查询里，LUID、LUID 是否有效、节点掩码三项的取值都跟着同一个适配器 LUID 走。rusticl 逐项向屏的回调取值（见 `src/gallium/frontends/rusticl/api/device.rs` 的 `CL_DEVICE_LUID_KHR`、`CL_DEVICE_LUID_VALID_KHR`、`CL_DEVICE_NODE_MASK_KHR` 三个分支）：

| 查询 | rusticl 的取法 | gallium panfrost 的回调 | 适配器 LUID 非 0 时 | LUID 为 0 时 |
|---|---|---|---|---|
| `CL_DEVICE_LUID_VALID_KHR` | 屏有 `get_device_luid` 回调即为真 | LUID 非 0 才装 `panfrost_get_device_luid` | `CL_TRUE` | `CL_FALSE` |
| `CL_DEVICE_LUID_KHR` | 回调写出的 8 字节，没有回调时全 0 | `panfrost_get_device_luid` | 适配器 LUID 的小端 8 字节 | 全 0 |
| `CL_DEVICE_NODE_MASK_KHR` | `get_device_node_mask` 的返回值，没有回调时 0 | `panfrost_get_device_node_mask`，Windows 上总是装 | 1 | 0 |

- 判定只有一份：`pan_device_id.h` 的 `panfrost_luid_valid` 判 LUID 是否有效，`panfrost_device_node_mask` 按它给掩码。装不装 LUID 回调与掩码取几都调这两个函数，三项查询因此不会互相矛盾。
- 掩码取 1 的原因：LUID 有效时，掩码必须恰有一位为 1，这一位是设备在适配器里的节点号 `[参考: OpenCL-CTS 43111c0c7c7f/test_conformance/computeinfo/device_uuid.cpp:192]`。本驱动的适配器只有一个 GPU 节点（节点 0）。Vulkan 驱动在同一条件下把 `deviceNodeMask` 写成 1，见 `src/panfrost/vulkan/panvk_physical_device.c`，两个接口报的值相同。
- LUID 为 0 表示这个内核设备对象不走 WDDM 后端，没有适配器可指，掩码报 0。
- 屏只装 LUID 回调而不装节点掩码回调时，rusticl 报"LUID 有效、掩码 0"。OpenCL 一致性测试 `computeinfo` 的 `device_uuid` 用例按"有效 LUID 的掩码恰有一位"判定，这种组合判失败。开发板实测的失败输出是 `Device LUID: dab7000000000000`、`Node mask  : 00000000`、`Wrong amount of bits set in node mask (0 != 1) with valid LUID`。

## 建屏流程

1. pipe_loader 先查询后端的 driconf，把选项描述与通用选项合并后解析进 `dev->option_info`，再把结果经 `pipe_screen_config` 传进 `create_screen`。
2. `create_screen` 先看 `config->options_info->info`。为空说明选项没解析出来，按 driconf 一步失败处理，销毁未交出的 kmod 设备后返回空。
3. 把 kmod 设备传给 `panfrost_wddm_screen_create(kdev, config)`。这一步一进去设备就归 gallium：屏建成与否都由 gallium 销毁它，本模块之后不再访问（见 `panfrost_drm_public.h`）。
4. 屏建成后先调一次 `panfrost_screen_open_disk_cache` 打开屏的磁盘着色器缓存（Windows 上建屏时不打开，见 [rusticl 的磁盘着色器缓存](../disk-cache/design.md)），再套一层 `debug_screen_wrap`，与 galsmoke、d3d10umd 的做法一致（见 `galsmoke.c`）。打开函数把参数当作 panfrost 屏本身，因此在套壳之前调用；打不开时不缓存，建屏仍然成功。
5. 释放设备时，kmod 设备只有"没交出去"的那一份才由本模块销毁；交出去的随屏一起毁。

driconf 的选项描述是 `pan_driconf`，从 `panfrost/driinfo_panfrost.h` 取，与 galsmoke 同款。选项缓存的两个结构体挂在 `pipe_loader_device` 上，由 `pipe_loader_base_release` 释放。因此屏必须先于设备释放：rusticl 的 `PipeScreenWithLdev` 把两者放在同一个对象里，屏用的是设备持有的那份缓存。

## 设计选择

| 选择 | 理由 | 被否决的做法 | 依据 |
|---|---|---|---|
| 新后端只在三个条件同时成立时加入 | 当不是 Windows、或没开 panthor-win、或没开 gallium panfrost 时，这套设备没有意义。因此新后端的文件与 `-DHAVE_PIPE_LOADER_WDDM` 都套在这三个条件与同一个宏下，Linux 行为不变。 | 无条件加入：Linux 上会引入没有对应物的探测路径。 | 见 `src/gallium/auxiliary/pipe-loader/meson.build` |
| WDDM 后端排在 DRM 之后、软件设备之前 | 当适配器没有 PCI 地址、只有 LUID 时，DRM 后端无法报告它。放在软件设备之前让硬件排在 llvmpipe 前面。 | 放在软件设备之后：硬件设备会被 llvmpipe 掩盖。 | 见 `pipe_loader.c` |
| 设备类型报告为 `PIPE_LOADER_DEVICE_PLATFORM` | 当适配器只有 LUID、没有 PCI 地址时，`u.pci` 的厂商号与芯片号无从填。因此按平台设备类型上报。 | 报告 PCI 设备类型：没有 PCI 地址可填。 | 见 `pipe_loader_wddm.c` |
| 屏先于设备释放 | 当屏用的是设备持有的那份选项缓存时，先释放设备会让屏读到已经释放的缓存。因此 `PipeScreenWithLdev` 把两者放在同一个对象里，按先屏后设备的次序释放。 | 先释放设备：屏的选项缓存变成悬空引用。 | 见 `pipe_loader.c`、`pipe_loader_wddm.c` 与 `mesa/pipe/screen.rs`（`struct PipeScreenWithLdev` 的 `ldev`、`screen` 两个字段） |
| 节点掩码与 LUID 是否有效用同一个判定 | LUID 有效而掩码为 0 不合扩展的规定，一致性测试判失败。两项由同一个纯函数给出，装了 LUID 回调就一定报 1。 | 在回调里写死返回 1：LUID 为 0 的设备也报 1。不装回调：rusticl 报 0，与有效的 LUID 矛盾。 | 见 `pan_device_id.h`、`pan_screen.c`；开发板实测 |

## 依赖的原因

- 本模块要 GPU 内核驱动的用户态后端 `pan_wddm_kmod.c` 提供 `pan_wddm_kmod_enumerate_adapters` 与 `pan_wddm_kmod_dev_create` 两个入口；这两个入口不可用时，探测无法报告任何设备。
- 建屏要 gallium panfrost 的 `panfrost_wddm_screen_create`；它同时是 [panfrost 计算能力](../panfrost-caps/README.md)（CMP-RCL-PCAPS）填上限的那个屏。
- 板上验证要等 [目标库与导出](../target/README.md)（CMP-RCL-TGT）的导出表补齐：`RusticlOpenCL.dll` 没有导出函数时，`clprobe -icd` 停在 `GetProcAddress`，探测路径无法执行到。
