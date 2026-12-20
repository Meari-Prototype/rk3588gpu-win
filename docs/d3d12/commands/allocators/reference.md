# 命令分配器的参考

上级：[命令分配器](README.md)。归属模型、生命周期与校验规则见 [design.md](design.md)；后端表命令九项与 PanVK 一侧入口见[命令缓冲接入的参考](../cmdbuf-hook/reference.md)。

## 设备核心表的八项

实现都在 mesa 的 `src/panfrost/d3d12/d3d12_cmd_pool.c`，声明在同目录 `d3d12_cmd_pool.h`；`command_lists` 区的填表在 `d3d12_cmd_area.c` 的 `d3d12_ddi_area_command_lists`，写入 0109 设备核心表的下标 29～32（命令池）与 92～95（命令录制器）[SDK: um/d3d12umddi.h:13492-13495、13574-13577]。参数校验的纯函数在 `d3d12_cmd_rules.h`。

| 表项 | 入参 | 返回值 | 说明 |
|---|---|---|---|
| `pfnCalcPrivateCommandPoolSize`（_0040，下标 29） | 设备、`D3D12DDIARG_CREATE_COMMAND_POOL_0040` | 对象字节数；`pArgs` 为空回 0 并写一行原因 | 参数是否可用由建池入口判定 |
| `pfnCreateCommandPool`（_0040，下标 30） | 设备、描述、`D3D12DDI_HCOMMANDPOOL_0040` | 成功 `S_OK`；设备或私有内存为空、`PoolFlags` 不合格 `E_INVALIDARG`；后端缺失 `E_FAIL`；后端失败回它的 `HRESULT` | 校验 → 后端建池 → 对象就地构造并写建成行；后端失败时再调一次后端拆池收尾（[design.md](design.md)"生命周期"） |
| `pfnDestroyCommandPool`（_0040，下标 31） | 设备、池句柄 | 无 | 先通知正在录制的列表（`d3d12_cmd_list_pool_destroyed`）、清掉以本池为目标的录制器的目标，再经后端拆 PanVK 命令池（连带收回命令缓冲），释放链表结点，写销毁行；句柄为空或没有建出只写原因 |
| `pfnResetCommandPool`（_0040，下标 32） | 设备、池句柄 | 无 | 有正在录制的列表写原因、不复位；其余经后端复位并把"已用"链表整体移入"空闲"链表 |
| `pfnCalcPrivateCommandRecorderSize`（_0040，下标 92） | 设备、`D3D12DDIARG_CREATE_COMMAND_RECORDER_0040` | 对象字节数；`pArgs` 为空回 0 | 同上 |
| `pfnCreateCommandRecorder`（_0040，下标 93） | 设备、描述、`D3D12DDI_HCOMMANDRECORDER_0040` | 成功 `S_OK`；不合格 `E_INVALIDARG` | 只校验并记 `QueueFlags`：录制器不建后端对象，目标池由设目标入口事后改 |
| `pfnDestroyCommandRecorder`（_0040，下标 94） | 设备、录制器句柄 | 无 | 从目标池的录制器链表上摘下，写销毁行；目标池不受影响 |
| `pfnCommandRecorderSetCommandPoolAsTarget`（_0040，下标 95） | 设备、录制器句柄、池句柄 | 无 | 改目标池并挂到它的录制器链表上（从旧目标池的链表上摘下）；池句柄为空按清除处理；池没有建出写原因、保持原目标 |

- 两个"算私有内存大小"入口不校验 `PoolFlags` 与 `QueueFlags`：返回值装不下错误码，校验由建入口做。
- 建成行与销毁行第一次写关键行、之后只在详细开关下写（应用会建大量分配器）。录制器的建成行按队列类型（3D、COMPUTE、COPY）各写第一次：三类录制器收到的 `QueueFlags` 原值都留在日志里。
- 池与录制器不记五类未释放计数；建拆是否配对由单测按后端调用次数核对（`D12-CMD-ALLOC (object)`）。

## 命令列表一方用的入口

声明在 `d3d12_cmd_pool.h`，命令列表对象模块（`d3d12_cmd_list.c`，[命令列表](../command-lists/README.md)）在复位与关闭时调用；池自身的状态不加锁，只有录制器链表在一把锁之内（[design.md](design.md)"命令缓冲的归属"与录制器一节）。

| 入口 | 返回值 | 说明 |
|---|---|---|
| `d3d12_cmd_recorder_target_pool(recorder)` | 目标池，没有建出、没有目标或目标池已销毁时 `NULL` | 复位时先取它；取不到由命令列表一方拒绝复位 |
| `d3d12_cmd_recorder_queue_flags(recorder)` | 建录制器时收下的 `QueueFlags`，没有建出回 0 | 只写进复位成功行（`recorder QueueFlags=0x<x>`），复位不比对录制器与列表的 `QueueFlags`（[命令列表的设计](../command-lists/design.md)的"复位参数的校验规则"）。开发板实测计算列表的录制器是 0x7、列表是 0x6 |
| `d3d12_cmd_pool_acquire(pool, recording_list, out_cmdbuf)` | 成功 `S_OK`；`recording_list` 或 `out_cmdbuf` 为空、池里已有正在录制的列表 `E_INVALIDARG`；后端失败回它的 `HRESULT`；池没有建出 `E_FAIL` | 先取空闲链表、没有时后端分配新的；成功后句柄进"已用"链表、池记下正在录制的列表；复用句柄失败时放回空闲链表。`recording_list` 为空必须拒绝：登记为空会让"同一池一张录制中"与"录制中复位被拒"两道判定静默失效 |
| `d3d12_cmd_pool_recording_end(pool, cmdbuf)` | 成功 `S_OK`；后端结束失败回它的 `HRESULT` | 经后端 `cmdbuf_end` 结束录制；命令缓冲留在"已用"链表，登记解除（后端失败同样解除，不挡池复位与下一次取用） |
| `d3d12_cmd_pool_release_recording(pool, recording_list)` | 无 | 只解除登记，不调后端：命令列表销毁时调用；登记不是这张列表时链表不变 |

查询函数（只读，供命令列表一方与单测）：`d3d12_cmd_pool_is_created`、`d3d12_cmd_pool_free_count`、`d3d12_cmd_pool_used_count`、`d3d12_cmd_pool_recording_list`、`d3d12_cmd_recorder_is_created`。

## 临时缓冲

声明在 `d3d12_cmd_pool.h`，块的分法、复位与销毁见 [design.md](design.md)"临时缓冲"。调用方是带计数缓冲的间接执行（[间接执行](../dispatch-indirect/README.md)）：取一段之后经后端的 `cmd_dispatch_indirect` 按偏移派发。

| 入口 | 返回值 | 说明 |
|---|---|---|
| `d3d12_cmd_pool_scratch(pool, size, align, &buffer, &offset, &gpu_address)` | 成功 `S_OK`；池没有建出 `E_FAIL`；`size` 为 0、`align` 不是 1～65536 的 2 的幂、`size` 取整溢出、输出指针为空 `E_INVALIDARG`；建块失败回 `d3d12_heap_create` 或后端建缓冲的 `HRESULT` | 线性分配：块内按 `align` 取整已用长度再取这一段；比 64 KiB 大的请求单独建一块、整块归这次请求，池复位之后已空闲的块可以被同一请求复用；当前块放不下时先找已有的 64 KiB 块，找不到才新建。失败时三个输出都写 0 |
| `d3d12_cmd_pool_scratch_block_count(pool)` | 块的条数；没有建出回 0 | 单测核对跨块与销毁后的归零 |
| `d3d12_cmd_pool_scratch_bytes(pool)` | 本次复位以来交出的字节数；没有建出回 0 | 池复位之后回 0 |

命令池持有的两组虚拟查询池（[design.md](design.md)"命令池持有的查询池"）：

| 接口 | 返回 | 说明 |
|---|---|---|
| `d3d12_cmd_pool_query_slot(pool, kind, &backend_pool, &index)` | 成功 `S_OK`；池没有建出、后端缺三项之一 `E_FAIL`；`kind` 不是遮挡（0）或变换反馈（1）、输出指针为空 `E_INVALIDARG` | 从这一组取一个槽：当前池的 256 个槽给完时经后端建一个新池并整池主机复位，成功后交出后端池句柄与槽下标 |
| 命令池复位时的整池复位 | 无 | 两组各池在主机上复位，下次取槽从第一个池的第 0 槽开始；某个池复位失败时写一行原因、分配位置不动 |
| 命令池销毁时 | 无 | 两组逐池经 `query_pool_destroy` 拆掉，释放结点 |

## 日志行

| 触发 | 日志行的关键内容 |
|---|---|
| 建池 | `pfnCreateCommandPool: command pool <地址> created`；第一次写关键行，之后只在详细开关下写 |
| 拆池 | `pfnDestroyCommandPool: command pool <地址> destroyed: acquired <次数>, resets <次数>`；同上 |
| 建录制器 | `pfnCreateCommandRecorder: command recorder <地址> created: queue flags 0x<值>`（`QueueFlags` 的原值）；每类队列各写第一次，之后只在详细开关下写 |
| 拆录制器 | `pfnDestroyCommandRecorder: command recorder <地址> destroyed`；同上 |
| 池复位（详细开关） | `pfnResetCommandPool: command pool <地址> reset: <条数> command buffer(s) recycled` |
| 取用（详细开关） | `d3d12_cmd_pool_acquire: command pool <地址>: command buffer <地址> acquired for command list <地址> (reuse yes/no, free <条数>, used <条数>)` |
| 结束（详细开关） | `d3d12_cmd_pool_recording_end: command pool <地址>: command buffer <地址> ended` |
| 池销毁时清掉录制器的目标（详细开关） | `pfnDestroyCommandPool: command pool <地址>: <个数> command recorder(s) lose their target`（个数为 0 时不写） |
| 池销毁时登记的列表没有建出 | `pfnDestroyCommandPool: command pool <地址> was recording for command list <地址>, which was not created, nothing is cleared`；只写第一次 |
| 设目标池（详细开关） | `pfnCommandRecorderSetCommandPoolAsTarget: command recorder <地址>: target pool <地址>`；空句柄写 `target cleared` |
| `PoolFlags` 或 `QueueFlags`、`RecorderFlags` 被拒 | `<入口名>: command pool desc rejected / command recorder desc rejected: <字段>=<原值> (<原因>)`；同一原因只写第一次，之后只计数 |
| 录制中复位被拒 | `pfnResetCommandPool: command pool <地址> is recording for command list <地址>, the command pool is not reset`；只写第一次 |
| 第二张列表取用被拒 | `d3d12_cmd_pool_acquire: command pool <地址> is already recording for command list <地址>, command list <地址> is rejected, return E_INVALIDARG (0x80070057)`；只写第一次 |
| 取用登记为空 | `d3d12_cmd_pool_acquire: command pool <地址>: recording_list is NULL, return E_INVALIDARG (0x80070057)`；只写第一次 |
| 后端建池、复位、取用或结束失败 | `<入口名>: ... backend cmd_pool_create / cmd_pool_reset / cmdbuf_acquire / cmdbuf_end returned HRESULT 0x<值>`；只写第一次；PanVK 一侧的原因行见[命令缓冲接入的参考](../cmdbuf-hook/reference.md) |
| 建临时缓冲的块（详细开关） | `d3d12_cmd_pool_scratch: command pool <地址>: <字节数> byte scratch block <地址> created (heap <地址>, buffer <地址>, GPU address=0x<地址>)` |
| 分配临时缓冲（详细开关） | `d3d12_cmd_pool_scratch: command pool <地址>: <字节数> byte(s) at offset=<偏移> align=<对齐> in scratch block <地址>, GPU address=0x<地址>` |
| 临时缓冲的大小、对齐或输出被拒 | `d3d12_cmd_pool_scratch: command pool <地址>: scratch desc rejected: size/<字段>=<原值> (<原因>), return E_INVALIDARG (0x80070057)`；输出指针为空写成 `invalid argument: buffer=<值> offset=<值> gpu_address=<值> is NULL`；只写第一次，之后只计数 |
| 临时缓冲的池没有建出 | `d3d12_cmd_pool_scratch: command pool <地址> was not created (magic 0x<值>), return E_FAIL (0x80004005)`；只写第一次 |
| 临时缓冲的块没有主机内存 | `d3d12_cmd_pool_scratch: command pool <地址>: no host memory for a <字节数> byte scratch block, return E_OUTOFMEMORY (0x8007000e)`；只写第一次 |
| 本构建没有建缓冲的后端 | `d3d12_cmd_pool_scratch: this build has no buffer create backend, command pool <地址> does not serve a <字节数> byte scratch block, return E_FAIL (0x80004005)`；只写第一次 |
| 临时缓冲的块无法创建 | `d3d12_cmd_pool_scratch: command pool <地址>: heap for a <字节数> byte scratch block was not created (HRESULT 0x<值>)`；建缓冲失败时写 `buffer over the <字节数> byte scratch heap <地址> at offset 0 was not created ... the heap is released`；只写第一次 |

## 电脑上的检查

单测 `D12-CMD-ALLOC (object)`（`mesa` 的 `src/panfrost/d3d12/tests/d3d12_cmd_pool_test.c`，假后端与假运行时）：按区填表与私有内存；建拆与建成行、销毁行；`PoolFlags` 与 `QueueFlags`、`RecorderFlags` 的"未定"取值逐个拒绝；录制器的设目标、换目标、清除与对没有建出的池设目标；池销毁清掉仍以它为目标的录制器的目标、通知登记的列表，池的私有内存销毁后被覆写时录制器不再读它，录制器先销毁时池销毁不访问录制器的内存；取用、两条链表与后端调用次序（建池、取用、结束、复位、复用）；录制中复位被拒；第二张列表取用被拒；取用登记为空被拒（链表与登记不变）；后端建池与取用各注入一次失败，失败后后端建与拆次数相等、链表复原；空参数；两个线程各用自己的池建拆 200 次；两个线程同时改同一个池的录制器链表（一个录制器在池 A 与池 B 之间、另一个在池 A 与没有目标之间各来回 20000 次，最后都挂到池 A），池 A 销毁之后两个录制器的目标都是空。临时缓冲的用例：对齐 4、16、1、256 与线性分配、跨块、比一块大的请求单独一块（按 64 KiB 取整）、复位之后回到起点并复用已有的块（没有新的建块调用，含大于一块的请求复位后复用同一块）、对齐与大小的边界（65536）、建块的堆描述落到后端的取值（整块大小、64 KiB 对齐、`DEVICE_LOCAL`）、建块的导入与建缓冲两处失败注入（后端建与拆次数相等、分配计数回到基线）、参数逐个拒绝（大小、对齐的"未定"取值、输出指针、取整溢出、池没有建出）。上板时要核对的项见[命令缓冲接入的测试](../cmdbuf-hook/testing.md)的"开发板上的检查"。
