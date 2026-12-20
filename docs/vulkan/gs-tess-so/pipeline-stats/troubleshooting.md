# 管线统计查询的排障

本文件写管线统计查询在开发板上出过的问题：现象、原因与处理，以及在开发板上换用自己编的驱动的办法。原理见[设计](design.md)。

- 文档号：`VK-GTS-STATS`。

## 录制时断言

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `vkgeom -stats` 进程中止：`Assertion failed: start + count <= CS_REG_SCRATCH_COUNT, file ..\..\src\mesa-s13gs\src\panfrost\vulkan\csf\panvk_cmd_buffer.h, line 262`，一项结果都没打出 | 渲染通道内结束、含片元调用位的查询，推迟到 EndRendering 置可用位。那一段若把"已挂链"标志放在 18 号暂存寄存器，v10、v11 只有 0～17 号，录制时 `cs_scratch_reg_tuple` 断言。第一个走到这里的是 `stats-fs`：它在渲染通道里画完再结束查询 [推断]。不带断言的构建会写到硬件 84 号寄存器，那是命令流里记顶点/分块子队列进度号的位置 [推断] | "已挂链"标志用这一段空着的 9 号；三个寄存器号集中定义，编译期按各架构的暂存寄存器个数核对（`panvk_cmd_gs_params.h` 的 `panvk_scratch_ranges_ok`、`csf/panvk_vX_cmd_draw.c` 的 EndRendering 一段） | 按本节下方的判读说明与日志行查 |

读这条日志时注意：标准输出经管道传回时是整块缓冲的，进程在断言里 `abort` 不会把它写出去。因此"一项结果都没有"不说明断言发生在第一项，断言之前执行完的 `stats-ia`、`stats-index`、`stats-index-u8` 的结果也丢了 [推断]。stderr 不缓冲，断言行与 `MESA:` 日志仍然出现。

## 计算调用计数恒为 0

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `vkgeom -stats` 里 `stats-cs: compute invocations is 0, want 64`，`stats-bits` 单开计算调用位与九位全开两轮都是 0；同一轮里图形各项计数（输入装配、顶点、几何、裁剪、片元）全对，查询池、可用位与复制都正常（开发板实测） | 计数根本没有发出。`vkgeom` 的计算着色器 `stats_cs.comp` 主体为空，按 v10 编出 0 字节，`panvk_shader_upload` 见到 0 字节不建 SPD。`cmd_dispatch` 开头按"没有着色器"直接返回，计数若写在函数末尾，就跟着这次派发一起被跳过。图形各项计数在绘制路径上发，不受影响 | 计算调用计数发在"空着色器跳过派发"的判断之前。发不发计数只看活动查询的基址与启用位，发不发计算作业只看着色器有没有代码，两件事由 `panvk_dispatch_plan_get` 分别判定（`panvk_cmd_gs_params.h`、`csf/panvk_vX_cmd_dispatch.c`） | 按本节下方的判读说明与日志行查 |

判读时依据的对照：

- 两种计数写法结果逐字相同，说明问题在两者共用的前提上，不在怎么写计数。共用的前提只有两条：`cmd_dispatch` 走到计数这一步，以及活动查询的状态。后者放在命令缓冲的公共状态里，绘制与派发读同一份。
- 排除查询收尾：`stats-gs` 与 `stats-cs` 用同一条无片元位的 End 路径，`stats-gs` 通过；计数写在顶点/分块命令流上，与 End、复制同一条流。
- 排除寻址：写入侧与读取侧用同一个压缩算式，开发板上三种池子形状（1、2、9 个报告）的图形计数全对。
- 空主体编出 0 字节有单测核对：`stats_cs` 的 SPIR-V 原样嵌进 `panvk_nir_lower_poly_test`，按 v10 编译后断言 0 字节、每组 64 线程。

若仍不是 64，按读到的值查：

| 读到的值 | 查什么 |
|---|---|
| 0 | 计数内核的入参：三个字的地址与内容（1、1、1），计数器地址，每组线程数（64）。内核本身在 v10 预编译产物里，程序号 50 |
| 64 的整数倍，不等于 64 | 同一条查询是否被计了多次 |

## 复位后复制，可用位非 0

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 一致性测试 `dEQP-VK.query_pool.statistics_query.reset_before_copy.*` 中没报"不支持"的用例全部失败，日志是 `Fail (Availability bit nonzero after resetting query or dstOffset wrong values)`；同样的计数器在 `reset_after_copy`、`host_query_reset` 与普通用例里都通过。`multiple_queries` 里不带等待位的复制用例另有几条失败（开发板实测） | 命令流复制结果时，带 `VK_QUERY_RESULT_64_BIT` 也只写可用位的低 32 位。测试先把目标缓冲填成 `0xff`，复位后可用位读回来是 `0xffffffff00000000`，不是 0。`multiple_queries` 把这样的可用位当成可用，核对的是未写完或从未开始的查询的计数，核对失败。另外，不带等待位与部分结果位时，不可用的查询也写了结果值，与规范不符 | 可用位按结果的字宽写，64 位时高 32 位写 0；不带等待位与部分结果位时，结果值只在可用时写。布局由 `panvk_query_copy.h` 计算，见[设计](design.md)的"复位与复制" | 按本节下方的判读说明与日志行查 |

判读时依据的对照：

- 只有"复制时要求写可用位、且期望可用位为 0"的用例失败。`host_query_reset` 也写可用位，但期望可用位非 0，`0xffffffff00000001` 同样非 0，因此通过；`reset_after_copy` 复制时不要求写可用位。
- CPU 读回（`vkGetQueryPoolResults`）按字宽写可用位，没有这个问题；时间戳查询由 libpan 内核复制，同样没有。

## 在开发板上换用自己编的驱动

不装驱动包、不改注册表，让一个进程只加载自己编的 `vulkan_panfrost.dll`：

1. 把 `vulkan_panfrost.dll` 拷到开发板上自己的目录，例如 `C:\rock5t\dev\vk-gts-stats\fix\`。
2. 在开发板上另写一份驱动清单（JSON），`library_path` 写这个 DLL 的绝对路径，其余字段照构建目录里的 `panfrost_icd.aarch64.json`。构建目录里的那份用的是相对路径，拷到别处后不能直接用。
3. 运行测试的进程设环境变量 `VK_DRIVER_FILES`（旧名 `VK_ICD_FILENAMES`）指向这份清单。加载器只加载这一份，不再加载显示适配器注册的 DriverStore 驱动与 `HKLM\SOFTWARE\Khronos\Vulkan\Drivers` 下的驱动。
4. 这个进程必须是中完整性级别。经 ssh 登录的管理员会话是高完整性级别，加载器在高完整性级别的进程里忽略这两个环境变量（开发板实测，加载器版本 1.3.300.0）。`runas /trustlevel:0x20000` 只把管理员组改成仅拒绝，完整性级别仍是高，同样被忽略。做法是复制本进程的令牌，把完整性级别标签降为 Medium（`S-1-16-8192`），再用 `CreateProcessAsUser` 启动；降低自己令牌的完整性级别不需要特权，也不改系统设置。

核对换上的是哪一份：给进程加 `VK_LOADER_DEBUG=driver,warn,error`，stderr 里应有 `Found ICD manifest file <自己的清单>` 与 `Searching for ICD drivers named <自己的 DLL>`，并且不出现 `rk3588gpu.inf` 目录下的 `panfrost_icd.aarch64.json` 与 `vulkan_panfrost_arm64.dll`。在高完整性级别下运行时，后两者会出现，说明环境变量没有生效。
