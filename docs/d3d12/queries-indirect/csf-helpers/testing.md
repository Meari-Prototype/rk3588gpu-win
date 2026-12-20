# CSF 条件与循环辅助的测试

本文件写条件跳过在电脑上的单测、Vulkan 一侧的回归与上板时要核对的项。判定与理由见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "panvk_cond_render_test cs_builder_tests d3d12_panvk_device_test"` | 三个 exe 的末行分别是 `RESULT pass (0 failure(s))`、`[  PASSED  ] <n> tests.`、`RESULT PASS`；退出码 0 |
| ARM64 实体 | 同一脚本换 `-Arch arm64` | 改动的驱动文件 0 警告；`vulkan_panfrost` 与 `rk3588gpu_umd12` 两个目标链接通过，后者只导出 `OpenAdapter12` |

`panvk_cond_render_test`（`src/panfrost/vulkan/tests/panvk_cond_render_test.c`）自己建命令流构造器，直接调包装的开始与结束，按字段逐条解包核对（操作码、条件、偏移与寄存器）：

| 用例 | 覆盖 |
|---|---|
| `test_disabled` | 包住一条 `MOVE32`：输出与不包装时逐字相同、条数相同 |
| `test_enabled_nequal` | 开、不反转：依次载入地址、载入 32 位值、一条条件分支；分支的条件是执行条件的反（`EQUAL`），偏移使跳转落在被包住的最后一条指令之后 |
| `test_enabled_equal` | 开、反转：分支的条件是 `NEQUAL` |
| `test_inherited` | 继承：载入的源是子队列上下文寄存器加 `cond_render_flag` 的偏移，分支条件是 `EQUAL`（非零即执行） |
| `test_while_loop` | 包住一个 `cs_while` 循环：分支跳过整个循环 |

真后端用例在 `d3d12_panvk_device_test` 与 `d3d12_cmd_panvk_cases.c`：

- 建成行的启用特性一段含 `multiDrawIndirect=1, drawIndirectFirstInstance=1, drawIndirectCount=1, conditionalRendering=1`（假 kmod 设备是 v10）。
- `predicate_group`：取命令缓冲 → 设谓词（`cover_meta` 假）→ 录一次派发 → 设谓词（`cover_meta` 真）→ 录一次缓冲拷贝与一次整张清颜色图像 → 清谓词 → 结束命令缓冲，返回成功；每步之后经读回钩子核对是否开着、地址与 `cover_meta`。
- 拒绝两项各写一行原因：偏移 2、命令缓冲为空。
- `d3d12_panvk_api_test_c` 与 `_cpp`：两个新入口的函数指针各核一次。

## Vulkan 一侧的回归

条件渲染是 Vulkan 的公开扩展，物理设备在 v10 起报告它。上板时按下面的项核对 Vulkan 驱动的行为不变：

1. `vkgfx` 与 `vkgeom`（离屏）各运行一次，末行与上一包相同。
2. `dEQP-VK.conditional_rendering.*` 子集（1000 条）运行一次，与 Mesa 在 RK3588 上的已知结果比对，没有新增失败。这一组是"判据不写一致性测试"的例外：Vulkan 一侧的条件渲染只有它能覆盖。

## 开发板上的核对

1. 探针 `-pred`：除 `pred_so` 外全部 `PASS`（步骤见[预测的测试](../predication/testing.md)）。谓词为"跳过"时拷贝、解析与清除的目的内容不变，说明 meta 覆盖生效。
2. 同一进程的驱动日志：内部设备建成行的四项特性为 1；没有 `ddi stub: command list pfnSetPredication` 一行。
3. 谓词相关的各组之后 GPU 没有停止响应、没有超时恢复：被跳过的块里没有同步与 `RUN_FRAGMENT`。
4. 谓词不开时的回归：`-draw`、`-qry`、`-gts`、`-gsh`、`-ebar`、`-compute`、`-cmd` 各组的末行与上一包相同。命令流里多了指令会让这些组出现差异。
5. 结果写进本文件的验证记录与[探针的测试](../../testing/probe-graphics/testing.md)。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-22 | —（未上板） | `panvk_cond_render_test` 五项通过；`cs_builder_tests` 与 `d3d12_panvk_device_test` 通过；真后端用例的设置、覆盖 meta、清除与读回通过。 |
| 2026-11-29 | 30.0.1129.954 | 整合探针通过：`qry` `RESULT pass=8 fail=0 exit=0`，`pred` `RESULT pass=24 fail=0 exit=0`（`pred_so` 两行 SKIP），`indir` `RESULT pass=14 fail=0 exit=0`；内核日志 E 行、页错误与超时行 0 |
