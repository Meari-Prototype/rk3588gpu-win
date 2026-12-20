# 协作矩阵的参考

本文件列出 `RK_VK_CMAT` 的取值、建设备时写的那行日志，以及 `vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR` 报出的六组属性。

## 开关

| 架构 | 缺省 | 取值 | 含义 |
|---|---|---|---|
| v11 及以后 | 打开 | 恰好是 `0` 时关闭，其余文本（含空串）打开 | 有 MMUL，规则与 `RK_VK_RT` 相同 |
| v10 | 关闭 | 恰好是 `1` 时打开，其余文本（含不设与空串）关闭 | 没有 MMUL，乘加由子组洗牌加标量乘加模拟，比应用自己的内核慢一到两个量级，缺省不报 |
| v6～v9 | 关闭 | 写什么都不改结论 | 子组不是 16（v6/v7 是 4/8、v8 是 8），模拟的 4×4 线程网格前提不成立 |

不报时扩展 `VK_KHR_cooperative_matrix`、特性 `cooperativeMatrix` 与六个属性组都不报。

- 判定是纯函数 `panvk_cmat_enabled_for_arch(arch, text)`（`src/panfrost/vulkan/panvk_cmat_switch.h`），三个架构档与"恰好是 1 / 恰好是 0"的边界在单测 `panvk_cmat_switch_test` 里逐条核对。建物理设备时用 `os_get_option` 读一次，进程内复用；扩展表、特性表与属性查询三处读同一份结论。
- 不报时 `cooperativeMatrix` 为假，`cooperativeMatrixSupportedStages` 为 0，属性查询交回 0 组；`vkcompute -cmat` 写一行 `TEST cmat SKIP reason=no-extension`。
- 开发板上打开这一路要显式写 `RK_VK_CMAT=1`（x64 与 arm64 两个架构的探针都要），关掉写 `RK_VK_CMAT=0`；不写时按缺省关闭。

## 日志行

建设备时写一行，英文：

```
panvk: cooperative matrix support <enabled|disabled|not supported> (v<n>, RK_VK_CMAT=<值或 unset>); MMUL is <available|emulated with subgroup shuffles>
```

| 字段 | 取值 |
|---|---|
| `support` | `enabled`：按上面的规则报出（v10 需 `RK_VK_CMAT=1`，v11 及以后不设 `RK_VK_CMAT=0`）；`disabled`：架构是 v10 及以后但不报；`not supported`：架构低于 v10 |
| `v<n>` | 编译进驱动的架构号 |
| `RK_VK_CMAT` | 环境变量的原文；不设时写 `unset` |
| `MMUL` | v10 写 `emulated with subgroup shuffles`（`panvk_nir_lower_cmat_emul.c`）；v11 及以后写 `available` |

## 六组属性

`vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR` 在 v10 及以后、开关打开时按顺序交回六组；范围都是 `VK_SCOPE_SUBGROUP_KHR`，`saturatingAccumulation` 都是 `VK_FALSE`。

| 序号 | M | N | K | A 类型 | B 类型 | C 类型 | 结果类型 |
|---|---|---|---|---|---|---|---|
| 1 | 4 | 4 | 4 | `VK_COMPONENT_TYPE_FLOAT32_KHR` | `VK_COMPONENT_TYPE_FLOAT32_KHR` | `VK_COMPONENT_TYPE_FLOAT32_KHR` | `VK_COMPONENT_TYPE_FLOAT32_KHR` |
| 2 | 16 | 16 | 16 | `VK_COMPONENT_TYPE_FLOAT32_KHR` | `VK_COMPONENT_TYPE_FLOAT32_KHR` | `VK_COMPONENT_TYPE_FLOAT32_KHR` | `VK_COMPONENT_TYPE_FLOAT32_KHR` |
| 3 | 4 | 8 | 8 | `VK_COMPONENT_TYPE_FLOAT16_KHR` | `VK_COMPONENT_TYPE_FLOAT16_KHR` | `VK_COMPONENT_TYPE_FLOAT32_KHR` | `VK_COMPONENT_TYPE_FLOAT32_KHR` |
| 4 | 16 | 32 | 32 | `VK_COMPONENT_TYPE_FLOAT16_KHR` | `VK_COMPONENT_TYPE_FLOAT16_KHR` | `VK_COMPONENT_TYPE_FLOAT32_KHR` | `VK_COMPONENT_TYPE_FLOAT32_KHR` |
| 5 | 4 | 16 | 16 | `VK_COMPONENT_TYPE_SINT8_KHR` | `VK_COMPONENT_TYPE_SINT8_KHR` | `VK_COMPONENT_TYPE_SINT32_KHR` | `VK_COMPONENT_TYPE_SINT32_KHR` |
| 6 | 4 | 16 | 16 | `VK_COMPONENT_TYPE_UINT8_KHR` | `VK_COMPONENT_TYPE_UINT8_KHR` | `VK_COMPONENT_TYPE_UINT32_KHR` | `VK_COMPONENT_TYPE_UINT32_KHR` |

- 六组与上游 PanVK 的属性表相同。上游只在 v11 起报，因为 MMUL 从 v11 才有；本驱动在 v10 上以子组洗牌加乘法模拟，`RK_VK_CMAT=1` 时也报（缺省不报，理由见上表）。
- 属性表只列这六组，其它类型组合由应用按扩展规则当作不支持（`vkcompute -cmat` 写 `SKIP reason=no-shader`）。
- 扩展的特性 `cooperativeMatrixRobustBufferAccess` 为假；属性 `cooperativeMatrixSupportedStages` 只有 `VK_SHADER_STAGE_COMPUTE_BIT`，与降低只在计算阶段运行一致。
