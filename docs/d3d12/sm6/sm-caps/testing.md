# 着色器模型报告的测试

本文件写着色器模型判定与能力回答的单测、探针 `-sm6` 的判据，以及上板时要核对的项。判定与回答的规则见 [design.md](design.md)，字段与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 单测组 | 可执行文件 | 覆盖的内容 |
|---|---|---|
| `D12-SM6-CAPS (rules)` | `d3d12_sm_rules_test.exe` | 十一个 `*_RELEASE_*` 取值与两种型号名；架构 10、12、13 的表值都判到 6.9、没有条件名，长向量两项为真与 1024；表值把 `long_vector` 置假、上限置 4 时停在 6.8、条件名 `longVector`；6.0 一级五条（子组宽 2 与 3、去掉 quad 或 shuffle、去掉片元阶段、两个布局特性都去掉、`shaderInt16`）各停在 5.1；两项 FP32 反规格化属性各去掉一次停在 6.1；6.6 一级四条各去掉一次停在 6.5（线性组导数、缓冲区 64 位原子、8 位整数、计算阶段不在 `requiredSubgroupSizeStages` 里且波宽不固定）；去掉 `shaderQuadControl` 与 `shaderMaximalReconvergence` 各停在 6.6；去掉 `shaderDrawParameters` 停在 6.7；`maxVectorComponents` 取 1023、`maintenance9`、`shaderInt64`、`storageBuffer16BitAccess` 各缺一次停回 6.8 并写对条件名；四元组导数与多重采样存储图像不参与判定；组共享 64 位原子不参与判定；列表函数的容量 16、容量 7、容量 0 与数组为空，最高 6.8 时返回十项、最高 6.9 时返回十一项且第十一项是 `0x00060095`；截断的六组输入；架构号 0、7、9、11、99 返回假且不写输出；`d3d12_sm_rules_for_adapter` 的三种依据（`valid=0`、架构 9、开发板实测 GPU 号 `0xa8670005` 判到 6.9、没有条件名，同一份表值上类型化资源的 64 位原子回答为真）；运行时的十一条一致性规则按校验串逐字比较并核最低档与层级边界；1004 三项（原生 16 位、组共享与类型化资源的 64 位原子）的最低档、强制置真与假优先，类型化资源一项另核 GPU 不支持时强制置真也为假；子组阶段的表值架构 10 是 `0x3f`、12 与 13 是 `0x30`，去掉四个图形阶段时判定不变；三个诊断开关的文本解析、含 `6_9` 的取值表与截断到 6.2 后的连续列表 |
| `D12-LOAD-CAPS` | `d3d12_caps_test.exe` | 1012：容量 16 时返回十一项且逐项与 [reference.md](reference.md) 的列表相同，回答行不带 `capped_by=`，没有"停在某一档"的原因行；只把构建号换成 110 时回答十项（到 6.8）、回答行含 `capped_by=DDI build 0118`，截断原因行调两次只写一行；构建号 118 时十一项；`RK_D3D12_SM_MAX=6_8` 时十项、`capped_by=RK_D3D12_SM_MAX`；截到 6.2 时个数回答 4，容量 2 时仅写 5.1 与 6.0 两项；没有硬件事实时返回两项并写一行原因。1004：六版结构（20、36、40、44、60、64 字节）各一次，`Native16BitOps`、`AtomicInt64OnGroupShared`、`AtomicInt64OnTypedResource`、`AtomicInt64OnDescriptorHeapResource`、`WaveMMATier` 逐字段核对；开发板实测的 `DataSize=64` 按原样输入，核对回答行的全文；缺省回答是 `Native16BitOps=TRUE AtomicInt64OnTypedResource=TRUE AtomicInt64OnGroupShared=TRUE AtomicInt64OnDescriptorHeapResource=TRUE`，网格导数在网格特性可用且最高档不低于 6.6 时为真、为假时写一条原因行，没有类型化资源的原因行，没有自检拒绝行；表值去掉长向量并把 `shaderImageInt64Atomics` 置假时，类型化资源一位在 6.8 为假并写一行原因，强制置真也为假；最高档 6.9 且 `Native16BitOps` 被强制置假时写一行 6.9 必需能力的原因。1079：缺省 `AdvancedTextureOpsSupported=TRUE WriteableMSAATexturesSupported=TRUE`；把 1077 置假时两项都为假，前者的原因写 1077 回答假，后者的原因写前者回答假，各仅一次；最高档截到 6.6 时两项为假并各写一行原因；存储图像采样数只报 1 倍时只写可写多重采样纹理的一条原因。1091：最高档 6.8 且 1079 高级纹理操作回答真时 `ExtendedCommandInfoSupported=TRUE`、`SampleCmpGradientAndBiasSupported=TRUE`；把 1077 置假时后者为假并写一行原因；低于 6.8 时两项为假并写一行原因。1006：`BarycentricsSupported` 在架构 10 且几何开关打开、`DataSize=124` 时为真并有说明行，开关关闭、架构 9、`hw.valid=0` 与最高档 6.0 时各为假并写对应原因，同一原因只写一次，`DataSize=28` 的结构没有这一项、结构之后的字节不动。`SM_MAX`（含 `6_9`）与 `SM_FALSE` 的全部组合经 1004、1006（`_0089`，124 字节）、1077、1079、1091 与 1012 的实际回答核自洽；`SM_TRUE` 复现两条运行时拒绝，同名时假优先 |
| `D12-LOAD-DEV` | `d3d12_device_test.exe` | 默认假后端建设备：存下的最高一档是 6.9、没有条件名、建成行有 `shader model 6.9 (no condition unmet)`，没有"与适配器回答不同"一行；把 `long_vector` 置假、上限置 4 后判到 6.8、条件名 `longVector`，写一行 `the shader model on the device is 6.8, the adapter answered 6.9`；把 `shader_int16` 置假后建设备，结果是 5.1 并写一行"与适配器回答不同"的原因；能力一项返回假时建设备仍成功、按 6.0、写一行原因；假后端的 `adapter_hw` 返回 `valid=0` 时适配器按 6.0 回答、设备仍判到 6.9，原因行写出 `hw.valid=0` |
| `D12-PVK-DEV` | `d3d12_panvk_device_test.exe` | 假 kmod 设备（架构 10）上 `panvk_d3d12_internal_shader_caps` 返回的值换成判定输入后，与 `d3d12_sm_inputs_for_arch(10, ...)` 逐字段相等（两个计算导数、两个四元组特性、多重采样存储图像、`shaderDrawParameters` 与图像 64 位原子都为真，子组阶段是 `0x3f`）；经前端后端表调一次 `shader_caps`，返回真，最小子组大小是 16 |

运行方式：在 x64 档构建并运行这几个单测，末行分别为 `d3d12_sm_rules_test: PASS (0 checks failed)`、`d3d12_caps_test: PASS (0 checks failed)`、`d3d12_device_test: PASS (0 checks failed)`、`RESULT PASS`。

## 探针 `-sm6`

`d3d12probe.exe -sm6` 对每个目标适配器建一次 `1_0_CORE` 设备，先打印设备回答的最高着色器模型与几项能力，再运行二十七个子测试。首行格式、各项的判定与 WARP 上的结果见[探针：12_x](../../testing/probe-12x/README.md)（`D12-TEST-P12X`）。与本模块有关的判据：

- 首行的 `highest` 是 `6_8`：这是运行时按 1012 的列表回答 `CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL)` 的结果。驱动判到 6.9 并列出 `0x00060095`，现装运行时的 1012 核对不识别 6.9 正式版，把最高档截到 6.8。
- 最高档达到 6.8 之后，6.2～6.8 的各项不再因档位打 `SKIP`；6.9 的两项另按档位打 `SKIP reason=shader_model need=6_9 have=6_8`。6.7、6.8 的纹理项另按能力位判断，高级纹理操作为假时 `sm67_cmp_level`、`sm67_raw_gather`、`sm67_prog_offset`、`sm67_int_sample` 与 `sm68_cmp` 打 `SKIP reason=cap field=...`。

## 开发板上的检查

全部离屏，没有可见画面。上板时核对下列四项。

1. 运行 `d3d12probe.exe -sm6`：首行 `highest=6_8`、`bary=1`；计算项全部 `PASS`；`sm69_isspecial_f16` 与 `sm69_long_vector8` 为 `SKIP reason=shader_model need=6_9 have=6_8`；6.7、6.8 的纹理项与三项重心坐标项运行并 `PASS`；末行 `fail=0`。当 `sm6_denorm` 不通过时，6.2 一级不检查 `denormBehaviorIndependence` 的前提不成立，判定要改回 vkd3d-proton 的条件，本驱动将报告 6.1。
2. 驱动日志 `C:\rock5t\tmp\d3d12umd-<进程号>.log` 没有 `shader model capped at 6.8: longVector is false` 一行；建设备成功，建成行是 `pfnCreateDevice: shader model 6.9 (no condition unmet)`，没有 `the adapter answered` 一行。
3. 1012 的回答行为 `pfnGetCaps: Type=1012 DataSize=16 answer=models=5_1,6_0,6_1,6_2,6_3,6_4,6_5,6_6,6_7,6_8,6_9 count=11`。
4. 1004 的回答行末尾是 `Native16BitOps=TRUE AtomicInt64OnTypedResource=TRUE AtomicInt64OnGroupShared=TRUE AtomicInt64OnDescriptorHeapResource=TRUE`，没有三项 64 位原子报假的原因行，没有 `does not pass the D3D12 runtime check` 自检行。出现 `D12P-CREATE … hr=0x887a0020` 且 1005 后立即销毁设备时，按[故障排查](troubleshooting.md)核对。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-17 | 30.0.1117.1631 | 开发板（arm64，两个 GPU 适配器）：建设备 `hr=0x00000000`；1004 回答 `Native16BitOps=TRUE AtomicInt64OnGroupShared=FALSE`，没有运行时规则自检行，1005 之后是 1062。`RK_D3D12_SM_TRUE=AtomicInt64OnGroupShared` 时建设备 `hr=0x887a0020`，自检行指出 6.5 不满足运行时规则，1005 之后是 `pfnDestroyDevice`。`-sm6` 两个适配器 `highest=6_5`、`int64_atomic_groupshared=0`、`int64_atomic_typed=0`，`RESULT pass=10 fail=0 exit=0`，4 项 `SKIP reason=shader_model need=6_6 have=6_5`；驱动日志 `shader model capped at 6.5: computeDerivativeGroupLinear is false`。 |
