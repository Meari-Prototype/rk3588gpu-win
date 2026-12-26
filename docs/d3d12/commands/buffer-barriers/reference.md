# 缓冲与全局屏障的参考

上级：[缓冲与全局屏障](README.md)。判定与合成规则见 [design.md](design.md)；录制态核对与错误回报见[命令列表](../command-lists/reference.md)；阶段与访问常量的取值与编译期核对见[命令缓冲接入](../cmdbuf-hook/reference.md)。

## 命令列表表的一项

实现在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_barrier.c`，判定与换算的纯函数在同目录 `d3d12_barrier_rules.h`（header-only，声明在 `d3d12_cmd_barrier.h`）；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0108 命令列表表的下标 17。入口没有返回值：参数不合法写一行原因、跳过该项（`pBarriers` 为空时跳过整次调用），录制中后端失败进入出错态并经 `pfnSetCommandListErrorCb` 报一次（[命令列表](../command-lists/reference.md)）。公共的录制态核对在 `d3d12_cmd_list_state.c` 的 `d3d12_cmd_list_recording_target`，后端失败的回报在同一个文件的 `d3d12_cmd_list_backend_failed`。

| 表项 | 入参 | 说明 |
|---|---|---|
| `pfnResourceBarrier`（_0022，下标 17） | 列表、`Count`、`D3D12DDIARG_RESOURCE_BARRIER_0022` 数组 | 转换的资源是纹理时按 `Subresource` 判定（全部子资源或小于子资源个数），其余三类屏障不看资源类型；全部完整屏障项合成一条全局屏障交后端表的 `cmd_barrier`；`Count` 0 什么也不录 |

## 纯函数头

声明在 `d3d12_barrier_rules.h`（static inline），实现与单测共用；阶段与访问掩码取 `d3d12_cmd_rules.h` 的 `D3D12_CMD_STAGE_*` 与 `D3D12_CMD_ACCESS_*`。

| 入口 | 返回值 | 说明 |
|---|---|---|
| `d3d12_barrier_flags_plan(flags, err)` | `FULL` / `SKIP`（BEGIN_ONLY）/ `REJECT` | 拆分标志与未知位的判定；`REJECT` 时 `err` 带字段、取值、原因串与 `HRESULT` |
| `d3d12_barrier_states_convert(states, queue_flags, field, err, out_stages, out_access)` | 1 / 0（未知位） | 一组状态位换算成阶段与访问的并；`queue_flags` 是列表建立时的 `QueueFlags`；`COMMON`（0）按全部阶段与内存读写；换算表见 [design.md](design.md) |
| `d3d12_barrier_state_bit_convert(bit, queue_flags, out_stages, out_access)` | 无 | 单个状态位的换算（上一入口逐位调它） |
| `d3d12_barrier_queue_shader_stages(queue_flags)` | 阶段掩码 | 列表所属队列的着色器阶段：3D 为光栅化前的着色器、片元与计算着色器，COMPUTE 为计算着色器，COPY 与没有类型位为 0 |
| `d3d12_barrier_uav_masks(queue_flags, &src_stages, &src_access, &dst_stages, &dst_access)` | 无 | UAV 屏障的两侧：都按 `UNORDERED_ACCESS` 换算 |
| `d3d12_barrier_combine_init` / `d3d12_barrier_combine_add` | 无 | 一次调用的合成容器：四个掩码按位或，`full_count` 计完整屏障项数 |
| `D3D12_BARRIER_ALL_SRC_*` / `D3D12_BARRIER_ALL_DST_*` | 宏 | 别名与区间屏障的固定掩码 |
| `D3D12_BARRIER_STATES_KNOWN`、`D3D12_BARRIER_FLAGS_KNOWN`、`D3D12_BARRIER_STATE_GENERIC_READ` | 宏 | 已知状态位全集、已知标志位、只读组合（SDK 头的 0x1 \| 0x2 \| 0x40 \| 0x80 \| 0x200 \| 0x800，DDI 头没有这个宏） |

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 合成成功（详细开关） | `pfnResourceBarrier: command list <地址>: <项数> item(s), <合成数> combined into one global barrier: stages 0x<源>->0x<目的>, access 0x<源>->0x<目的>` |
| 转换换算（详细开关） | `pfnResourceBarrier: ... pBarriers[<下标>] transition flags 0x<取值> states 0x<前>->0x<后> converts to stages 0x<源>->0x<目的>, access 0x<源>->0x<目的> (resource <地址>, subresource 0x<取值>)` |
| UAV 的单项（详细开关） | `pfnResourceBarrier: ... pBarriers[<下标>] UAV barrier flags 0x<取值> (resource <地址>), queue flags 0x<列表的 QueueFlags>: stages 0x<源>->0x<目的>` |
| 别名、区间的单项（详细开关） | `pfnResourceBarrier: ... pBarriers[<下标>] aliasing / ranged barrier flags 0x<取值> (resource <地址>)` |
| `BEGIN_ONLY`（详细开关） | `pfnResourceBarrier: ... pBarriers[<下标>] is BEGIN_ONLY, nothing recorded` |
| `Count` 0、合成数 0（详细开关） | `pfnResourceBarrier: ... count 0, nothing recorded` / `no full barrier in <项数> item(s), nothing recorded` |
| 状态不是录制态 | `pfnResourceBarrier: command list <地址> is created/closed, the call is rejected`；同一原因只写第一次 |
| `pBarriers` 为空而 `Count` 非 0 | `pfnResourceBarrier: ... invalid argument: pBarriers is NULL but Count=<条数>, the call is skipped` |
| 标志不合法 | `pfnResourceBarrier: ... pBarriers[<下标>] Flags=0x<取值> has unknown bits / combines BEGIN_ONLY and END_ONLY, the barrier is skipped`；同一原因只写第一次 |
| 状态位不合法 | `pfnResourceBarrier: ... pBarriers[<下标>] StateBefore/StateAfter=0x<取值> has unknown state bits, the transition is skipped`；两个字段各写第一次 |
| 转换的资源不是建出的资源（句柄为空或对象没有建出） | `pfnResourceBarrier: ... transition resource <地址> is not a created resource, the transition is not synthesized`；每设备第一次写全行，之后仅详细行并计数 |
| `Type` 不合法 | `pfnResourceBarrier: ... pBarriers[<下标>] Type=<取值> is not one of D3D12DDI_RESOURCE_BARRIER_TYPE (0..3), the barrier is skipped`；同一原因只写第一次 |
| 后端缺失或失败 | `pfnResourceBarrier: ... no command barrier backend / backend cmd_barrier returned HRESULT 0x<值> (...), the global barrier is not recorded`；同一原因只写第一次；PanVK 一侧的原因行见[命令缓冲接入的参考](../cmdbuf-hook/reference.md) |

## 电脑上的检查

单测 `D12-CMD-BBAR`（mesa 的 `src/panfrost/d3d12/tests/d3d12_barrier_rules_test.c`，假后端与假运行时）：前半直接 include `d3d12_barrier_rules.h` 逐值核对换算表与拆分标志，后半经命令列表表调 `pfnResourceBarrier` 核四类屏障与合成。覆盖的用例见 [testing.md](testing.md)。
