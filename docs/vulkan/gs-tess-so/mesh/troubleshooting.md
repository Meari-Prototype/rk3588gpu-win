# 网格着色模拟的排障

本文件按现象列出网格着色模拟的已知故障、原因与处理。

- 文档号：`VK-GTS-MESH`。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `mesh-tri` 通过之后在 `mesh-grid` 访问违例（0xc0000005），内核没有页错误；读 `gl_WorkGroupID` 或 `gl_GlobalInvocationID` 的网格着色器建管线时都会出现 | 编译接线里把基础工作组号与工作组大小代成常数的一步（`panvk_vX_shader_variants.c` 的 `panvk_lower_compute_dispatch_sysvals`）没有设插入点就建常数。`nir_shader_intrinsics_pass` 不替回调设插入点，常数插到无效位置，`nir_instr_insert` 读空指针。`mesh-tri` 不读组号，不产生这两条读取，不出错 | 已改为先把插入点设在这条读取之前。离线单测 `panvk_mesh_compile_test` 用开发板上的两份 SPIR-V 走驱动的完整编译链，改前在 `mesh-grid` 上复现同一个访问违例 | 按本行的项名与阶段、以及转储的栈查 |
| `vkgeom -mesh` 打印 `CRASH: exception 0xc0000005 in step '<项名>: <阶段>'`，没有 `RESULT` 行，内核没有页错误 | 用户态访问违例，发生在驱动的编译、录制或提交里；GPU 没有执行到出错的作业。阶段指出是哪一类调用（见 [testing.md](testing.md#崩溃行)）：`create pipeline` 是两段编译，`record` 是命令录制，`submit` 是提交与等待 | 记下项名与阶段，在 `WER=1` 下再运行一次取用户态转储，按转储的栈定位函数。阶段是 `create pipeline` 时先在电脑上用 `panvk_mesh_compile_test` 的做法（离线设备加驱动的 `compile_shader_variants`）编同一份 SPIR-V，能在电脑上复现。`(4,2,3)` 这类多组派发的组号、组数与输出槽地址已由离线单测逐组核对，与规范一致 | 按本行的项名与阶段、以及转储的栈查 |
| `vkgeom -mesh` 在第一项用描述符的网格着色器（`mesh-ssbo`）建管线时进程退出，标准错误一行 `Assertion failed: !"unexpected stage", file ...panvk_vX_nir_lower_descriptors.c`，退出码 0xc0000409；之前不用描述符的各项都通过 | 描述符降低按阶段取哑采样器下标的 `switch`（`create_copy_table`）只认顶点、片元、计算、几何与细分，不认网格与任务阶段，落到 `default` 的断言。这一段只在着色器用到描述符时执行，不用描述符的网格着色器不经过这里，不出错 | 已改：网格与任务阶段列入"哑采样器在最前"一组，与命令录制建的驱动表一致（见 [design.md](design.md#VK-GTS-MESH-COMP%20编译接线) 第 2 条）。离线单测 `panvk_mesh_compile_test` 用开发板上同一份 SPIR-V 与同一份管线布局编 `vkgeom` 的 16 项，改前在 `mesh-ssbo` 上复现同一个断言与退出码 | 按本行的项名与阶段、以及转储的栈查 |
| 异常码是 0xc0000409 而不是 0xc0000005 | 驱动按 `debugoptimized` 构建，断言打开；断言失败经 `abort()` 结束进程。电脑上的 x64 单测实测断言失败的退出码是 0xc0000409；开发板上取同一值是推断 [推断] | 先看标准输出的 `CRASH: abort in step '<项名>: <阶段>'` 一行，确定是哪一项、哪一类调用（见 [testing.md](testing.md#崩溃行)）；再按标准错误 `Assertion failed:` 一行的文件与行号查。阶段是 `create pipeline` 时，在电脑上用 `panvk_mesh_compile_test` 编同一份 SPIR-V 复现 | 按本行的项名与阶段、以及转储的栈查 |
