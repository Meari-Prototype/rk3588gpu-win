# 间接执行的状态参数的测试

本文件写改列表状态的间接执行在电脑上的单测与探针、上板时要核对的项与判读、验证记录。判定与理由见 [design.md](design.md)，接口与日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Src <mesa 工作树> -BuildDir <构建目录> -Target "d3d12_indirect_test d3d12_cmd_draw_test d3d12_caps_test d3d12_ddi_tables_test d3d12_cmd_bundle_test panvk_istat_test panvk_cond_render_test panvk_vs_attrib_test cs_builder_tests d3d12_panvk_device_test d3d12_panvk_api_test_c d3d12_panvk_api_test_cpp"` | 各 exe 的末行：`d3d12_indirect_test`、`d3d12_cmd_draw_test`、`d3d12_caps_test`、`d3d12_ddi_tables_test` 是 `: PASS (0 checks failed)`；`d3d12_cmd_bundle_test` 是 `: ok`；`panvk_istat_test` 与 `panvk_cond_render_test` 是 `RESULT pass (0 failure(s))`；`panvk_vs_attrib_test` 是 `all checks passed`；`cs_builder_tests` 是 `[  PASSED  ] 13 tests.`；`d3d12_panvk_device_test`、两个 api 用例是 `RESULT PASS`。退出码 0 |
| 内部接口覆盖 | 在 mesa 源码树根运行 `python -I src/panfrost/d3d12/tests/d3d12_panvk_api_coverage.py src/panfrost/vulkan/panvk_d3d12.h src/panfrost/d3d12/tests/d3d12_panvk_api_test.c src/panfrost/d3d12/tests/d3d12_panvk_api_test.cpp` | 末行 `RESULT PASS` |
| ARM64 链接核对 | 同一脚本换 `-Arch arm64` 与 `-Target "vulkan_panfrost rk3588gpu_umd12"` | 退出码 0；改动的编译单元没有新增的 `warning:`；libpan 的内核表含 `panlib_istat_instance_offsets` |
| 探针（WARP） | `pwsh -NoProfile -File mesa\tests\build-tests.ps1 -Arch x64 -Only d3d12probe -Src <mesa 工作树>` 之后 `& mesa\tests\out\x64\d3d12probe.exe -istat -warp` | 末行 `RESULT pass=11 fail=0 exit=0` |

## 单测覆盖

两个单测分工：`d3d12_indirect_test`（`src/panfrost/d3d12/tests/d3d12_indirect_test.c`）管签名、补丁表与前端两支的执行，用假后端与假运行时建出设备、缓冲、管线状态与命令列表；`panvk_istat_test`（`src/panfrost/vulkan/tests/panvk_istat_test.c`）管命令流补丁与守卫，在主机上用求值器执行录出的命令流。

### 前端：d3d12_indirect_test

| 分组 | 覆盖的内容 |
|---|---|
| `case_layout` | 12 种参数类型的字节数（绘制 16、带索引绘制 20、派发与网格派发各 12、光线追踪派发 104、顶点与索引缓冲视图各 16、三种根视图各 8、递增常量 0；根常量按 32 位值个数乘 4，个数 0 时为 0）；三种动作参数各只有一项时偏移 0、字节数为 16、20、12；四个基础排布 `[0, 8, 24]`、44，`[0, 16, 32, 48]`、68，`[0, 8]`、20，`[0, 0]`、16 |
| `case_state_layout` | 带状态参数的参数表按紧密排布：根常量加顶点缓冲 `[0, 4, 8, 24]`、40 字节；三种根视图加带索引绘制 `[0, 8, 16, 24]`、44；索引缓冲加两个顶点槽 `[0, 16, 32, 48]`、68；根常量加递增常量 `[0, 4, 4]`、20（递增常量不占字节）；计算签名 `[0, 16, 24]`、36；表项的根参数下标、目的偏移、个数与顶点槽号逐项取到 |
| `case_state_create` | 五种带状态参数的签名用各自相符的根签名建出，核对种类、动作参数偏移、一条命令的字节数、四个只读查询与参数表；计算签名步长 32、38 拒绝，36、40 收下；只改顶点与索引缓冲的签名不带根签名也收下；只有动作参数的签名四个查询都回答"没有"；带状态参数时步长不足写固定短语 |
| `case_state_rejects` | 第七步的六类拒绝各一条，字段、取值与原因短语逐个核对；同一原因只写第一次；顶点槽 31 收下 |
| `case_exec_state_draw` | 图形一支的三张签名：根常量与根 UAV（补丁表四项、动作偏移 16、步长 48）、根 CBV 与递增常量（动作偏移 8、步长 28）、索引缓冲加顶点槽与根常量（动作偏移 36、步长 56）；区间按 `(条数 - 1) × 步长 + 一条命令的字节数` 核对；列表没有绑定索引缓冲时照样录；两个管线状态各给一遍图元重启开关；执行之后一次普通带索引绘制重刷顶点缓冲、索引缓冲、拓扑与推常量 |
| `case_exec_state_filters` | 签名改的槽不在顶点输入里或是零绑定：补丁表里没有它；被改写的槽不走取零格式替换；列表的根参数类型不符、列表没有图形根签名：写原因、不录 |
| `case_exec_state_dispatch` | 计算一支：补丁表四项、动作偏移 16、步长 28；没有计数缓冲时派发参数取命令起点加动作偏移，状态值取命令起点；带计数缓冲时派发参数取临时缓冲、步长 12，状态值仍取参数缓冲；执行之后计算绑定点的推常量置脏 |
| `case_caps_1088` | 报 `D3D12DDI_EXECUTE_INDIRECT_TIER_1_1`（11）；回答行含 `ExecuteIndirectTier=11 (1_1)`；`DataSize` 取 4，0 与 8 拒绝 |

原有的分组（`case_area`、`case_private_size`、`case_argument_types`、`case_byte_stride`、`case_action_signatures`、`case_argument_count`、`case_action_rules`、`case_root_signature_and_node_mask`、`case_create_destroy`、`case_null_args`、`case_exec_no_count`、`case_exec_with_count`、`case_exec_scratch_reuse`、`case_exec_rejects`、`case_exec_draw_signature`）的期望随状态参数放开而更新：状态参数由 `E_NOTIMPL` 改为收下，1088 由 1_0 改为 1_1；其余输入与结果不变。

真后端的用例在 `src/panfrost/d3d12/tests/d3d12_draw_panvk_cases.c` 与 `d3d12_cmd_panvk_cases.c`：含递增常量与推常量项的绘制签名录制成功，录完之后推常量数据里的那个字是原值；两个入口的函数指针进 `d3d12_panvk_api_test_c` 与 `_cpp`。

`d3d12_panvk_device_test` 的 `istat_desc_convert_cases`（`d3d12_draw_panvk_cases.c`）核对转接处的换算 `d3d12_panvk_istat_desc`（`d3d12_panvk_backend.h`）。描述的每个字段取互不相同的值，换算两次。

| 换算 | 图元重启开关 | 核对 |
|---|---|---|
| 第一次 | `restart16` 开、`restart32` 关 | 两个开关与输入相同。项数、补丁项数组的地址、全零缓冲的句柄与字节数、全部取零格式与输入相同 |
| 第二次 | `restart16` 关、`restart32` 开 | 两类字段与第一次相同 |

两个开关都是 `bool`，一次换算里不能同时取互不相同的非零值，因此换算两次。删掉换算里任一开关的赋值时，有一次核对失败。

### PanVK：panvk_istat_test

求值器 `panvk_cs_eval.h` 执行 `MOVE48`、`MOVE32`、`ADD_IMMEDIATE32/64`、`UMIN32`、`LOAD_MULTIPLE`、`STORE_MULTIPLE` 与 `BRANCH`，跳过 `WAIT` 与 `NOP`，把 `RUN_*` 记成一次"发作业"事件；内存是一组（GPU 地址、字节数组）。语义照命令流的解释器。

| 分组 | 覆盖的内容 |
|---|---|
| 求值器自检 | 每种指令一条小程序，结果与手写的期望相同 |
| `test_count_guard` | 计数取 0、1、2、9、`0xFFFFFFFF`，序号取 0、1、3、8、9：标记是否写入与"计数大于序号"逐格相符；立即数核对 `i+1` 与 `-(i+1)` |
| `test_format_guard` | 格式取 42、57、0、41、`0xFFFFFFFF`：32 位那一遍仅在 42 时执行，16 位那一遍相反 |
| `test_combined` | 谓词、计数与格式三者组合：谓词值为 0 时一律跳过，为 1 且计数大于序号时执行 |
| `test_disabled` | 三者都不开：输出与不包装时逐字相同、条数相同；`panvk_cond_render_test` 不改即过 |
| `test_push_offset`、`test_push_patch` | 三份着色器（顶点、片元、计算）的位集与系统值个数不同，补丁命中后块里对应的字节是本条命令的值，其余字节不变；没有命中的项、状态不生效：零条指令 |
| `test_vb_patch_loaded`、`test_vb_patch_zero`、`test_vb_patch_two_slots`、`test_vb_patch_skipped` | 驱动集里缓冲描述符的字节数与地址、属性的步长取自命令；地址为 0 时写全零缓冲的地址与字节数、取零描述符的字 0、偏移 0、步长 0；两个槽各写各的；状态不生效或没有顶点缓冲项：零条指令 |
| `test_ib_shift` | 右移模拟对 16 位与 32 位的输入逐组核对，含第 31 位置位与全部位为 1 的取值 |
| `test_ib_regs_loaded`、`test_ib_regs_zero` | `IDVS` 的两个寄存器取命令里的地址与字节数；地址为 0 时写 `0x1000` 与 0 |
| `test_ib_block_loaded`、`test_ib_block_zero`、`test_ib_two_passes`、`test_ib_pass_table` | 参数块的地址字段与元素数字段按这一遍的位数补；两遍各写各的位宽与图元重启；每一遍的开关与位宽逐项核对 |
| `test_ib_precomp`、`test_ib_patch_skipped` | 预编译内核的参数拷进块之后补索引缓冲字段，补完清掉登记；没有登记或状态不生效时零条指令 |
| `test_instance_attrib`、`test_instance_args` | 只有被改写槽上的逐实例属性要修正；三者缺一个都不派发，参数按字段填出 |
| `test_vb_patch_board_vb` | 探针 `istat_vb` 的签名与参数：字节步长 48、三条命令，槽 0 步长 12、20、12，槽 1 步长 8，第三条命令槽 1 地址为 0。每条命令补自己的一份驱动集，整份逐字与期望相同：两槽的字节数与地址、位置号 0 与 1 的步长；第三条命令槽 1 写全零缓冲、位置号 1 换取零格式、偏移与步长 0 |
| `test_vb_patch_board_instance` | 探针 `istat_instance` 的签名与参数：字节步长 32、两条命令，只改槽 1，步长 8 与 16、字节数 32 与 64。驱动集里位置号 1 的步长取命令里的值、偏移不变；起始实例修正的掩码只有位 1，绘制参数地址是命令起点加 16，从那里读到的起始实例是 1 与 2 |
| `test_keep_vs_driver_set` | "沿用驱动集"的区间：生效的状态进入后为真、离开后为假；不生效的状态不进入；每条命令开始时为假 |

起始实例修正的算式（`panlib_istat_instance_offsets`）没有在主机上运行内核体：单测核对派发参数（驱动集地址、绘制参数地址、属性掩码、是否带索引），算式由探针 `istat_instance` 在板上判定。派发之后重写 `IDVS` 寄存器的次序要真的派发预编译内核，主机上的求值器不能执行，同样由探针 `istat_vb` 与 `istat_instance` 在板上判定。

## 探针的十一项

`d3d12probe -istat` 十一项，全部离屏、读回比对，没有可见画面。步骤、明细行格式与判据见[探针 `-istat` 的步骤](../../testing/probe-graphics/README.md)：

| 项 | 覆盖 |
|---|---|
| `istat_const` | 根常量两条命令一条：位移取四个值，逐像素与直接绘制相同 |
| `istat_views` | 根 CBV 与根 SRV：常量缓冲取不同偏移，SRV 取不同颜色 |
| `istat_vb` | 两个顶点槽，槽 0 的步长在命令间不同；第三条命令槽 1 的地址为 0（空视图） |
| `istat_ib` | 索引缓冲两遍：`R16_UINT` 与 `R32_UINT` 交替，第二条命令的基顶点非 0 |
| `istat_count` | 计数缓冲取 0、2、9，`MaxCommandCount` 为 4：分别画 0、2、4 条 |
| `istat_gpu` | 参数缓冲在默认堆上，计算着色器写出命令的参数，屏障之后执行 |
| `istat_incr` | 递增常量四条命令取 0、1、2、3；层级低于 1.1 时 `SKIP` 并写 `reason=tier_1_1` |
| `istat_compute` | 计算签名：根 UAV 与根常量，每条命令写自己的缓冲，逐双字与期望比对 |
| `istat_reset` | 执行之后不设常量直接画一次：运行时把根常量复位成 0 时，后一次绘制才落在目标里 |
| `istat_gs` | 带直通几何着色器的管线与线框管线各一遍，签名含根常量、索引缓冲与带索引绘制 |
| `istat_instance` | 槽 1 是逐实例数据，两条命令的起始实例为 1 与 2，步长不同 |

WARP 上十一项全部 `PASS`，末行 `RESULT pass=11 fail=0 exit=0`；WARP 报告层级 1.1，`istat_incr` 不跳过。`istat_vb` 的建立行写 `null_vb=zero_buffer`：WARP 把参数里的地址 0 当普通地址读并移除设备，因此 `-warp` 时改用一块全零缓冲，其余适配器写 `address0`。

## 开发板判据

1. `$env:RK_D3D12_LEVEL='11_0'; .\d3d12probe.exe -istat`：十一项 `PASS`（`istat_incr` 在本驱动上必须 `PASS`，不得 `SKIP`），末行 `fail=0`；输出与电脑上 WARP 的那份逐行对照。
2. 同一次的驱动日志：能力回答行有 `ExecuteIndirectTier=11 (1_1)`；建成行带 `state arguments`；没有 `changes list state` 与 `indirect state … rejected` 行。
3. 回归：推常量块、驱动集、索引缓冲的读取处、条件渲染包装与间接绘制的等待都改过，因此运行 `-indir`、`-pred`、`-draw`、`-input`、`-qry`、`-gts`、`-gsh`、`-ebar`，以及 `RK_D3D12='1'` 的 `-compute` 与 `-cmd`：各组末行与上一包相同；Vulkan 一侧的 `vkgfx`、`vkgeom`（离屏）末行相同；内核日志没有 E、页错误与超时恢复。
4. 判读：

| 现象 | 先查 |
|---|---|
| `istat_const`、`istat_views`、`istat_compute` 与直接一遍不同 | 推常量字的换算（根签名的推常量起点加目的偏移）；钩子的子队列与补丁末尾的等存储完成 |
| `istat_vb` 不同，或地址为 0 的那条命令不是全零 | 驱动集的描述符字段偏移；取零那一份的字 0 与偏移 |
| `istat_ib` 只有一种格式对 | 格式守卫的立即数 `-42`；两遍的位宽与图元重启 |
| `istat_count` 条数不对 | 计数守卫的 `i+1` 与 `-(i+1)`；守卫是否进条件渲染包装 |
| `istat_gs` 不同而 `istat_ib` 相同 | 几何与多边形模式路径的推常量块与参数块补丁 |
| `istat_instance` 不同 | 起始实例的字位置（带索引第 4 个字、不带第 3 个字）与内核前后的等待 |
| `istat_vb` 与 `istat_instance` 都是 `drawn=0`，其余项通过 | 起始实例修正内核派发之后有没有重写 `IDVS` 寄存器，见 [troubleshooting.md](troubleshooting.md) |
| 任一组之后 GPU 停止响应 | 守卫里是否包进同步；补丁的暂存寄存器是否与作业冲突 |
| 回归某组与上一包不同 | 状态不生效时命令流是否多了指令；间接绘制新加的等待 |

开发板上的结果写进本文件的验证记录与[探针的测试](../../testing/probe-graphics/testing.md)；1088 的实测写进[能力回答的设计](../../loading/caps/design.md)的验证记录。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-24 | —（未上板） | 电脑上的单测通过（`d3d12_indirect_test`、`panvk_istat_test`、`d3d12_cmd_draw_test`、`d3d12_caps_test`、`cs_builder_tests`、`panvk_cond_render_test`、`panvk_vs_attrib_test` 等）；`d3d12probe -istat -warp` 十一项，末行 `RESULT pass=11 fail=0 exit=0`。开发板未测。 |
| 2026-11-29 | 30.0.1129.255（ARM64，两个适配器） | 开发板实测 `RESULT pass=18 fail=4 exit=1`。不通过的是 `istat_vb`（`judged=4096 mismatch=481 drawn=0`）与 `istat_instance`（`judged=4096 mismatch=533 drawn=0`），每个适配器各一行；驱动日志的补丁表正常（改写槽掩码 `0x00000003` 与 `0x00000002`），没有拒绝行；内核日志没有 E 行、页错误与超时。WARP 上两项通过。原因是起始实例修正内核派发之后没有重写 `IDVS` 寄存器（见 [troubleshooting.md](troubleshooting.md)） |
| 2026-11-29 | —（未上板） | 修正之后电脑上的读数：`panvk_istat_test` 末行 `RESULT pass (0 failure(s))`（含按开发板两组签名的三个新用例），`d3d12_indirect_test` 末行 `d3d12_indirect_test: PASS (0 checks failed)`；ARM64 的 `vulkan_panfrost` 与 `rk3588gpu_umd12` 链接通过。派发之后重写寄存器的效果待开发板判定 |
| 2026-11-29 | 30.0.1129.546 | 通过（两个架构，`11_0`）：`-istat` `RESULT pass=22 fail=0 exit=0`，`istat_vb`、`istat_instance` 每个适配器 PASS；十一项名称与结论与 WARP 对照相同；内核日志 E 行 0 |
