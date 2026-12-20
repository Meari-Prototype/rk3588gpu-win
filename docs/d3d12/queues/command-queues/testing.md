# 命令队列的测试

本文件写建队列参数规则在电脑上的单测与上板时要核对的项。校验规则见 [design.md](design.md)，拒绝的原因短语见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-QUE-QUEUE` 一行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| 前端队列对象 | 同上 | `d3d12` 套件里的 `D12-QUE-QUEUE (object)` 一行 `OK`，其中含三类队列建拆、拒绝、后端失败注入与两个线程各建拆 20 个 |
| 后端表的队列 | 同上 | `d3d12` 套件里的 `D12-PVK-DEV` 一行 `OK`，其中含经后端表建拆队列的用例 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

单测直接 `include` 纯函数头，不建适配器、不建设备、不建队列；建队列参数与常量由用例自备。头文件不写日志，用例只核对返回值与错误结构。

后端表的队列用例在 `src/panfrost/d3d12/tests/d3d12_queue_panvk_cases.c`，由 `d3d12_panvk_device_test` 在内部逻辑设备建成之后、拆掉之前调用。用例用一个只填了内部逻辑设备的设备对象调真的后端表：建一条队列、提交一次空批、拆掉，核对假 kmod 的上下文建拆各一次、提交点从 1 起，以及参数为空时两个入口都拒绝。设备对象没有 D3D12 传输上下文，因此区段在这里是空操作；区段本身的行为由传输的单测核对。

## 单测的用例

`tests/d3d12_queue_rules_test.c` 按下面的分组逐项核对。

| 分组 | 覆盖的内容 |
|---|---|
| 接受的取值 | `QueueFlags` 取 0x1、0x2、0x4；`NodeMask` 取 0、1；`QueueCreationFlags` 取 0、1；`SchedulingGroup` 为空；三类队列与两个节点掩码、两个创建标志各组合一次。能力集：0x6（开发板实测的计算队列）、0x7 与 0x4（推断的直接队列与复制队列）、0x3、0x5 |
| 队列类型 | `d3d12_queue_flags_type` 对 0x1～0x7 逐值核对；0、0x8、0x10、0x18、0x70、0x80 回 0；带别的位的取值只看三类位。`d3d12_queue_flags_reject_reason` 对 0x1～0x7 回空、其余回对应的原因。`d3d12_queue_flags_same_type` 核对同类、不同类与两边都没有类型位 |
| `QueueFlags` 的拒绝 | 取 0、0x8、0x10、0x20、0x40、0x18、0xE、0x16、0x80、0x81、0xFFFFFFFF；每次核对字段名、原值与原因短语，原值是整份标志值 |
| 其余字段的拒绝 | `NodeMask` 取 2、3、0xFFFFFFFF；`QueueCreationFlags` 取 2、3、0xFFFFFFFF；`SchedulingGroup` 取非空指针；参数指针为空。错误结构传空时只核对返回值 |
| 队列类型名 | 0x1、0x2、0x4 各一次；0x6 回 `COMPUTE`，0x7、0x3、0x5 回 `3D`；0、0x8、0x10、0x80、0xFFFFFFF8 回 `unknown` |
| 命令列表的配对 | 三类队列各收一张同类的 `DIRECT` 列表；队列 0x6 收列表 0x6 与 0x2，队列 0x7 收列表 0x7 与 0x1；队列 0x6 拒绝列表 0x4 与 0x7，队列 0x7 拒绝列表 0x6；`BUNDLE`、列表的类型与队列不同（两个方向）、为空、带未知位、列表类型取 2 与 0xFFFFFFFF 各拒绝一次；错误结构传空时只核对返回值 |

- 头文件没有的枚举按"未定""未指定"取值输入：`D3D12DDI_COMMAND_QUEUE_FLAG_NONE`、`D3D12DDI_COMMAND_QUEUE_CREATION_FLAG_NONE`、空的 `SchedulingGroup`。
- 队列标志、创建标志、命令列表类型与 `D3D12DDIARG_CREATECOMMANDQUEUE_0050` 前三个字段的偏移用编译期断言核对。

## 前端队列对象的用例

`tests/d3d12_queue_test.c` 经 `d3d12_ddi_area_queues` 把三个设备核心表项装进设备核心表，再按运行时的方式调用。设备用假后端与假运行时建出，队列的私有内存由用例自备。按下面的分组逐项核对。

| 分组 | 覆盖的内容 |
|---|---|
| 按区填表 | 三个设备核心表项与命令队列表的 `pfnExecuteCommandLists` 非空；大小回对象字节数；命令队列表的两个 `void*` 占位保持空指针；描述为空时大小回 0 并写原因 |
| 三类队列建拆 | `QueueFlags` 取 0x1、0x2、0x4、0x6（开发板实测的计算队列）、0x7、0x3、0x5 各建一次拆一次；建成行的类型名与 `queue flags` 原值；后端收到运行时句柄与 `MEDIUM` 优先级；上下文与同步对象两类计数各加一、拆后减回；建成行（含 `priority MEDIUM`）与销毁行的内容；拆掉后对象的查询函数回零值 |
| 接受的边界 | `NodeMask` 取 1、`QueueCreationFlags` 取 `GLOBAL_REALTIME_PRIORITY` 时仍然建出，优先级仍按 `MEDIUM` 交给后端，并写一次退回行 |
| 辅助队列的组合 | 同一台设备上一份复制队列（`QueueFlags` 0x4）与一份视频解码队列（0x10，两个值取开发板实测的建成行）：复制队列不建视频组、上下文与同步对象各加一，解码队列按视频计划建组，两条拆掉后计数回到基线、组的各部分建拆配平 |
| 拒绝 | `QueueFlags` 取 0、8、0x10、0x20、0x40、0x18、0xE、0x16、0x80、0x81、0xFFFFFFFF；`NodeMask` 取 2、3、0xFFFFFFFF；`QueueCreationFlags` 取 2、3、0xFFFFFFFF；`SchedulingGroup` 取非空指针。每次核对返回值、没有调后端、计数不变与原因行 |
| 同一字段、不同原因 | `QueueFlags` 的 `PAGING` 与视频队列各写一行；重复的原因只计数，不再写行 |
| 空参数 | 设备、队列私有内存、描述指针各为空一次 |
| 后端失败注入 | `E_OUTOFMEMORY` 与 `E_FAIL` 各一次：回后端的 `HRESULT`、计数不变、对象没有建出 |
| 拆没有建出的对象 | 不调后端、不改计数、写一行原因；私有内存为空时同样只写原因 |
| 并发 | 两个线程各建拆 20 个队列：40 次建、40 次拆，计数回到基线 |

- 开发板实测的取值只有计算队列的 0x6，用例旁写"开发板实测"；直接队列的 0x7 与复制队列的 0x4 是推断，用例旁写 `[推断]`。其余拒绝的取值取"未定""未指定"的边界。
- 提交的配对（`tests/d3d12_queue_test.c` 的提交用例与 `tests/d3d12_cmd_list_test.c` 的能力集用例）：队列 0x6 收列表 0x6 与 0x2、队列 0x7 收列表 0x7 与 0x1，正常提交；队列 0x6 拒绝列表 0x4 与 0x7，拒绝行带 `queue QueueFlags=0x6`。
- 建成行与销毁行由日志收集器核对；每个拒绝用例开头清空日志与计数，因此"只写一次再计数"不影响逐条核对原因行。

## 开发板上的检查

运行时建设备期间不建队列；应用建队列时运行时才调 `pfnCreateCommandQueue`。`d3d12probe -queue` 的建队列子测试核对建队列参数与建成行，判据见[测试与回归](../../testing/README.md)。

| 日期 | 驱动包 | 结果 |
|---|---|---|
| 2026-11-11 | 30.0.1111.1949 | 探针建计算队列（`D3D12_COMMAND_LIST_TYPE_COMPUTE`），驱动收到 `QueueFlags=6`（COMPUTE 加 COPY），按当时"恰好一位"的规则拒绝：`pfnCreateCommandQueue: queue desc rejected: QueueFlags=6 (has more than one queue type), return E_INVALIDARG (0x80070057)`。运行时随即移除设备，应用在这一次与之后的调用上都返回 `0x887a0005`。两个架构、三组探针相同 |

- 上表之后规则改为按能力集收下（[design.md](design.md)"队列类型"）。改后的判据：驱动日志没有 `queue desc rejected: QueueFlags=`；建成行是 `created: type COMPUTE, queue flags 0x6, …`。
- 开发板实测（包 30.0.1112.204，核心级设备）：计算队列的建成行是 `created: type COMPUTE, queue flags 0x6, …`，复制队列是 `created: type COPY, queue flags 0x4, …`；计算列表与复制列表的录制器都是 `QueueFlags=0x7`，列表的 `QueueFlags` 分别是 0x6 与 0x4。直接队列在核心级设备上无法创建（运行时在这一等级只收计算与复制两类命令列表类型，依据是运行时反汇编 [推断]），它的 `QueueFlags` 要在驱动报 11_0 的设备上读取。
