# 16 位与 64 位运算的测试

本文件写原生 16 位、64 位整数与 64 位原子的单测、探针各项与上板核对项。取值规则见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 单测组 | 可执行文件 | 覆盖的内容 |
|---|---|---|
| `D12-DXIL-NIR` | `d3d12_shader_dxil_test.exe` | 假后端的缺省能力（等于架构 10 的表值）下翻译 `sm6_fp16`：加了原生 16 位（编号 16）与反规格化保留（编号 26）两个选项；`shader_float16` 置假时不加原生 16 位、反规格化保留不受影响；不接收能力的入口三个选项都不加；各种情况都能译出 |
| `D12-DXIL-HOOK` | `d3d12_shader_compile_test.exe` | 真后端（假 kmod 设备）上按内部设备启用的着色器能力翻译 `sm6_fp16` 与 `sm6_int64_atomic`，都经 PanVK 编成非空的 Mali 二进制；类型化资源上 64 位原子的五份语料 `sm66_typed_i64_*`（`R32G32_UINT`）译成 `R64ui` 图像与 `Int64ImageEXT`，编成非空二进制，内部设备不启用 `shaderImageInt64Atomics` 时被拒绝 |
| `D12-LOAD-CAPS` | `d3d12_caps_test.exe` | 1004 的六版结构：`Int64Ops`、`Native16BitOps`、`AtomicInt64OnGroupShared`、`AtomicInt64OnTypedResource`、`AtomicInt64OnDescriptorHeapResource` 逐字段核对，结构之后的字节不动；缺省 `Native16BitOps=TRUE AtomicInt64OnTypedResource=TRUE AtomicInt64OnGroupShared=TRUE AtomicInt64OnDescriptorHeapResource=TRUE`，没有类型化资源的原因行，自检通过；`SM_TRUE` 与 `SM_FALSE` 的全组合覆盖三项的强制取值与假优先；表值的 `shaderImageInt64Atomics` 置假时类型化资源一位在 6.8 也为假，原因行查询两次仅写一行；截到 6.5 时组共享与描述符堆两项为假并各写一行原因 |
| `D12-PVK-DEV` | `d3d12_panvk_device_test.exe` | 二十三项着色器特性在假 kmod 设备上启用；`panvk_d3d12_internal_shader_caps` 返回的二十三项与启用表逐项相同 |

末行分别是 `d3d12_shader_dxil_test: PASS (0 checks failed)`、`RESULT PASS`、`d3d12_caps_test: PASS (0 checks failed)`、`RESULT PASS`。

## 探针

`d3d12probe.exe -sm6` 与本模块有关的六项（写法与判定见[探针：12_x](../../testing/probe-12x/README.md)）：

- `sm6_fp16`（档位 6.2）：`-enable-16bit-types` 编的计算着色器，每个线程的低 16 位是整数 `2×下标+1` 的 FP16 位模式，高 16 位是 `1.0+2^-12` 在 FP16 里舍入的结果 `0x3c00`。
- `sm6_int64_atomic`（档位 6.6）：原始缓冲上 64 位整数的加与比较交换，期望按派发的线程数求得。最高档不低于 6.6 时这一项运行并判定。
- `sm66_int64_heap`（档位 6.6）：描述符表里的 `RWByteAddressBuffer` 上的 `InterlockedAdd` 与 `InterlockedMax`，核对 1004 的 `AtomicInt64OnDescriptorHeapResource`。
- `sm66_typed_i64_tex`、`sm66_typed_i64_buf`、`sm66_typed_i64_cmpxchg`（档位 6.6，另要 `AtomicInt64OnTypedResourceSupported`）：`R32G32_UINT` 的纹理与类型化缓冲上的 64 位原子，终值与比较交换的返回值逐值与期望表相同。判据见[着色器模型 6.x 的编译缺口的测试](../../../umd-common/shader-compiler/sm6-gaps/testing.md)。

## 开发板上的检查

全部离屏，没有可见画面。

1. 运行 `d3d12probe.exe -sm6`：`sm6_fp16`、`sm6_int64_atomic`、`sm66_int64_heap`、`sm66_typed_i64_tex`、`sm66_typed_i64_buf`、`sm66_typed_i64_cmpxchg` 为 `PASS`。
2. 驱动日志里内部设备建成行的启用特性一段，`shaderInt64`、`shaderInt16`、`shaderFloat16`、`shaderInt8`、`storageBuffer16BitAccess`、`uniformAndStorageBuffer16BitAccess`、`storageBuffer8BitAccess`、`uniformAndStorageBuffer8BitAccess`、`shaderBufferInt64Atomics`、`shaderSharedInt64Atomics`、`shaderImageInt64Atomics` 都是 `=1`。
3. 1004 的回答行末尾是 `Native16BitOps=TRUE AtomicInt64OnTypedResource=TRUE AtomicInt64OnGroupShared=TRUE AtomicInt64OnDescriptorHeapResource=TRUE`，没有三项 64 位原子报假的原因行；建设备没有以 `0x887A0020` 失败。内部设备建成行里的 `shaderSharedInt64Atomics=1` 与组共享一项的回答一致。开发板上这一行尚未确认。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| —（未上板） | — | 尚未上板；开发板上的检查见上一节。 |
