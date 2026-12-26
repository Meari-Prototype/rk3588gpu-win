---
id: D12-TEST-PCS
title: 探针：能力与计算
paths:
  - mesa/tests/d3d12probe/d3d12probe.c
  - mesa/tests/d3d12probe/d3d12probe_priv.h
  - mesa/tests/d3d12probe/d3d12probe_core.c
  - mesa/tests/d3d12probe/d3d12probe_device.c
  - mesa/tests/d3d12probe/d3d12probe_usage.c
  - mesa/tests/d3d12probe/d3d12probe_mem.h
  - mesa/tests/d3d12probe/d3d12probe_pso.h
  - mesa/tests/d3d12probe/d3d12probe_pso_dxil.h
  - mesa/tests/d3d12probe/gen-pso-dxil.ps1
  - mesa/tests/d3d12probe/d3d12probe_compute_dxil.h
  - mesa/tests/d3d12probe/hlsl/cs_table_struct_id.hlsl
  - mesa/tests/d3d12probe/d3d12probe_queue.h
  - mesa/tests/d3d12probe/d3d12probe_bind.h
  - mesa/tests/d3d12probe/d3d12probe_cmd.h
  - mesa/tests/d3d12probe/d3d12probe_compute.h
  - mesa/tests/d3d12probe/d3d12probe_bgp.h
  - mesa/tests/d3d12probe/d3d12probe_hang.h
  - mesa/tests/d3d12probe/d3d12probe_hang_dxil.h
  - mesa/tests/d3d12probe/hlsl/hang_cs.hlsl
  - mesa/tests/d3d12probe/d3d12probe_gva_dxil.h
  - mesa/tests/build-tests.ps1
---
# 探针：能力与计算

本模块是测试程序 `d3d12probe`：列出适配器与它们的 D3D12 属性，在各功能等级上调用 `D3D12CreateDevice`，记录返回值与期间装载的 DLL。

`-device` 建出设备后逐项查询能力，并做建拆循环。

`-devloop` 只做建拆循环，打印进程前后的句柄数与私有字节数。

`-mem` 建出设备后建拆五种堆、查三种缓冲的分配信息、建两个提交缓冲看 GPU 地址，再在自建的分配上做映射往返、放置、驻留与显存预算四项，查运行时特性 54 后做四项紧密放置对齐的查询、放置与纹理对齐。

`-gva` 建出设备后建满几 GiB 的应用堆，核对堆的 GPU 地址越过首窗、地址最高的一块上拷贝与根 SRV/UAV 的计算读回都对，再重现文明 6 的碎片形态（小堆建满、拆一半，再建一块 126.19 MiB 的上传堆）。子测试与判据归 [GPU 地址](../../memory/gpu-va/testing.md)（`D12-MEM-GVA`），探针源码 `d3d12probe_gva.h`。

`-pso` 建出设备后创建计算管线状态。

`-queue` 建出设备后建拆队列、在 CPU 上等待栅栏、核对两个队列之间的信号与等待次序，再取时间戳频率与时钟校准、建高优先级队列、对栅栏做驻留与逐出、建拆队列 200 次。

`-bind` 建出设备后建拆四类描述符堆，核对句柄增量与 CPU、GPU 两种起点，并打印大堆建拆前后的句柄数与私有字节数；再写缓冲视图、拷贝描述符，对描述符堆做驻留与逐出。

`-cmd` 建出设备后建拆命令分配器与命令列表、在计算与复制队列上做缓冲拷贝并读回比对、写 16 个立即写入再读回比对、做屏障（转换、拆分一对与资源为空的 UAV）、拷贝 16 MiB 前后各写一个时间戳读回比对、同一张已关闭的列表执行两次再复位分配器录一轮、建拆分配器与列表 200 次。

`-compute` 建出设备后录计算命令并派发，按根参数、描述符表、UAV 计数器与跨队列四组读回比对；再对原始、`R32_UINT`、`R16G16B16A16_UINT` 与 `R32_FLOAT` 四种缓冲 UAV 做整视图与矩形两轮清除，做四条派发参数的间接派发（带与不带计数缓冲），在一张列表上依次录端到端命令流（时间戳、UAV 屏障、清除与回读），并建拆管线状态与列表 200 次。

`-hang` 打开 DRED 后建出设备，先打印三项诊断（`D3D12_FEATURE_EXISTING_HEAPS` 的回答、`D3D12_FEATURE_D3D12_OPTIONS3` 的立即写入支持位、按 64 KiB 系统内存建一个已有内存堆的结果），提交一次死循环的计算着色器，等栅栏、读移除原因与自动面包屑，再按相反次序释放全部对象并新建一台设备运行一次读回。

`-dry` 把死循环换成有界循环，设备不会移除。电脑与开发板上用同一个程序。

## 职责

- 负责：`d3d12probe` 的子命令、输出行与判定规则；程序的构建登记。
- 不负责：被测驱动的行为，归[加载与设备](../../loading/README.md)（`D12-LOAD`）下各模块；回归脚本里的 D3D12 一步，归[回归步骤](../regression/README.md)（`D12-TEST-REG`）。

## 子命令

| 子命令 | 做什么 |
|---|---|
| `-caps`（缺省） | 列出 DXGI 与 DXCore 看到的适配器；查询每个适配器四个接口的用户态驱动文件名；对每个适配器按四个功能等级调用 `D3D12CreateDevice`；建出设备时打印几项能力；列出进程里与 D3D 有关的模块 |
| `-device` | 对每个硬件适配器按 `1_0_CORE`、`1_0_GENERIC` 各建一次设备；建出时逐项查询能力、打印设备对象的三项事实；再对第一个建出的等级做建拆循环 |
| `-loop <次数>` | `-device` 建拆循环的次数，取 1～1000，缺省 50；单独给出时按参数错误处理 |
| `-devloop <次数>` | 只做建拆循环：对每个目标适配器按 `1_0_CORE` 建拆设备，打印循环前后两次的进程句柄数与私有字节数；次数取 1～1000；与 `-device` 互斥 |
| `-mem` | 对每个目标适配器建一次 `1_0_CORE` 设备：五种堆各按 64 KiB 与 4 MiB 对齐建拆（适配器最高只到核心级时两种自定义堆仍然调用，不判定），查缓冲 1、65536、65537 字节的分配信息，建两个提交缓冲并打印 GPU 地址；上传堆与回读堆各映射写入图样再读回比对，上传堆的那一块另在一个工作线程反复写它的映射指针的同时被拷进回读堆（线程结束之后再拷一次作判据），128 KiB 堆上两个放置缓冲核对地址差与同偏移别名（自定义堆；适配器最高只到核心级时用上传堆），提交缓冲 `Evict` 再 `MakeResident` 后核对内容，建 64 MiB 堆前后各查一次显存预算；再按运行时特性 54 运行四项紧密放置对齐子测试：`mem_tight_caps` 查特性 54 的 `SupportTier`，`mem_tight_info` 查宽度 1、100、256、257、65537 的紧密缓冲的分配信息，`mem_tight_placed` 在 64 KiB 默认堆缓冲堆的偏移 0、256、65280 各放一块紧密缓冲并读回比对，`mem_tight_tex` 查紧密纹理、带渲染目标标志的同一描述与不带标志的同一描述的对齐，特性 54 不可用时四项按原因打 `SKIP`；再查六项相关能力并打印（`ARCHITECTURE1`、`EXISTING_HEAPS`、`OPTIONS16`、`OPTIONS17`、`OPTIONS19`、`OPTIONS20`），按 `ARCHITECTURE1` 换算 `GPU_UPLOAD` 的堆属性并与 `GetCustomHeapProperties` 比对，支持时建 GPU 上传缓冲做 CPU 写、GPU 读与 GPU 写、CPU 读两轮往返（适配器最高只到核心级时判定用的缓冲不带无序访问标志，带标志的一次只打印 `hr`）；默认堆带上写监视标志建一次、期望被拒绝，五种 CPU 可见的堆各建一次并核对写监视报告的页与一次数据拷贝，无法创建堆的种类只打印返回值；手动写入跟踪的标志在能力为假时建一次、期望被拒绝；再从三种已有内存（`VirtualAlloc` 写回缓存与写合并、匿名文件映射）各打开一个 128 KiB 的堆，核对 `GetDesc` 的堆描述、两个放置缓冲的 GPU 读与 GPU 写之后经应用自己的地址读到的内容，写合并一种打不开时只打印返回值；全组的 GPU 拷贝都在复制队列上执行；建不成设备时二十个子测试打 `SKIP`；与 `-device`、`-devloop`、`-bind`、`-cmd`、`-compute`、`-tex` 互斥 |
| `-pso` | 对每个目标适配器建一次 `1_0_CORE` 设备，运行 `pso_empty`、`pso_rsig`、`pso_root`、`pso_loop`、`pso_tables`、`pso_counter`、`pso_limits`、`pso_wave`、`pso_int64`。设备无法创建时九项打 `SKIP` 与 `hr`。`pso_tables` 的无界 SRV 范围一份按设备的资源绑定层级选期望：层级 2 以上须建成，层级 1 须由 `CreateRootSignature` 拒绝。`pso_int64` 在 `D3D12_FEATURE_D3D12_OPTIONS1` 查询成功且 `Int64ShaderOps` 为 0 时另打 `SKIP`，并打印 `WaveOps` 与 `Int64ShaderOps`；查询失败记失败。与 `-device`、`-devloop`、`-mem`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex` 互斥 |
| `-queue` | 对每个目标适配器建一次 `1_0_CORE` 设备：建计算与复制队列并读回 `GetDesc`，直接队列只打印返回值；队列 `Signal` 后经 `SetEventOnCompletion` 与 `WaitForSingleObject` 在 5 s 内返回，CPU `Signal` 后核对完成值；两个队列之间经栅栏排序，核对等待未提前解除与信号后 5 s 内到达，计算到复制、复制到计算两个方向各一次，再由 CPU 解除一次；取两个队列的时间戳频率，计算队列隔 100 ms 两次取时钟校准并核对两段时长相差不超过 1%；建 HIGH 优先级的计算队列，`GLOBAL_REALTIME` 只打印返回值；对栅栏做 `MakeResident` 与 `Evict`；建拆计算队列 200 次并打印前后的句柄数与私有字节数；建不成设备时七个子测试打 `SKIP`；与 `-device`、`-devloop`、`-mem`、`-pso`、`-bind`、`-cmd`、`-compute`、`-tex` 互斥 |
| `-bind` | 对每个目标适配器建一次 `1_0_CORE` 设备：四类各建 CPU 侧堆 1 个与 4096 个；着色器可见的 CBV/SRV/UAV 堆建 1 个与 1,000,000 个，采样器堆建 1 个与 2048 个，判 `S_OK`；视图堆 1,000,001 个、采样器堆 2049 个、着色器可见的 RTV 与 DSV 只打印 `hr`；适配器最高只到核心级时，采样器、RTV 与 DSV 堆仍然调用并打印 `hr`，不判定；四类增量大于 0；两块着色器可见视图堆的 CPU 起点与 GPU 起点非 0，两段 GPU 句柄区间不重叠；CPU 侧视图堆的 CPU 起点非 0；建拆 1,000,000 个的着色器可见视图堆 20 次、4096 个的 CPU 侧堆 200 次，前后打印句柄数与私有字节数，不判定；在 16 个描述符的 CPU 侧堆上写 11 个缓冲视图，设备未移除为通过；三次拷贝描述符，设备未移除为通过；对着色器可见视图堆、采样器堆与 CPU 侧堆做 `MakeResident` 与 `Evict`，返回 `S_OK` 为通过；建不成设备时六个子测试打 `SKIP`；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-cmd`、`-compute`、`-tex` 互斥 |
| `-cmd` | 对每个目标适配器建一次 `1_0_CORE` 设备：建命令分配器与命令列表并逐项判 `Close` 与 `Reset`，列表执行之后立即复位，同一分配器先后给两张列表，建拆命令列表 1000 次；上传堆 1 MiB 递增图案经 `CopyBufferRegion` 到默认堆、再到回读堆，执行、栅栏等待后逐字节比对，再用源偏移 3、目的偏移 1、长度 5 拷一次，`CopyResource` 整段一次，复制队列把整段链再拷一次；一张列表上写 16 个 `WriteBufferImmediate`（三种模式都有）拷到回读堆逐个双字比对，取不到 `ID3D12GraphicsCommandList2` 时打 `SKIP`；转换屏障夹住的拷贝链、一对拆分屏障与资源为空的 UAV 屏障各读回比对一次；拷贝 16 MiB 前后各写一个时间戳解析读回判时长，`CopyQueueTimestampQueriesSupported` 为真时在复制队列用 `COPY_QUEUE_TIMESTAMP` 堆再做一次，为假打 `SKIP`；新建 8 项的时间戳堆只写下标 0、解析全部 8 个；同一张已关闭的列表执行两次，栅栏到达后复位分配器再录；分配器与命令列表建拆 200 次并打印前后的句柄数与私有字节数；建不成设备时八个子测试打 `SKIP`；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-compute`、`-tex` 互斥 |
| `-compute` | 对每个目标适配器建一次 `1_0_CORE` 设备：录计算命令并派发。`compute_root` 用根 UAV、根 CBV 与 4 个双字的根常量各派发 1 组，读回 1、`0x11223344` 与四者之和；`compute_table` 在一块着色器可见堆上写原始 UAV、结构化 SRV 与类型化 UAV 三张表并派发，读回 6、`0x1000` 与 `id+1`；`compute_counter` 派发 32 组后读回结构化 UAV 的计数器为 32；`compute_queues` 在计算队列上五次派发写满 1 MiB，复制队列等待栅栏后拷到回读堆，读回逐双字比对；`compute_clear` 对四种缓冲 UAV 各做整视图与元素 8～24 的两轮清除并读回；`compute_indirect` 用四条派发参数的命令签名做间接派发，带与不带计数缓冲各一轮；`compute_e2e` 在一张列表上依次录时间戳、五次派发、UAV 屏障、清除另一块 UAV、两次拷贝与时间戳解析，执行后三块回读缓冲全部核对；`compute_loop` 建拆管线状态与列表 200 次，打印句柄数与私有字节数。建不成设备时八个子测试打 `SKIP`。与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-tex` 互斥 |
| `-hang [<毫秒>]` | 对每个目标适配器先经 `D3D12GetDebugInterface` 取 DRED 设置接口，把自动面包屑与页错误都设成强制打开，再按 `1_0_CORE` 建一次设备：先打印 `existing_heaps`、`wbi_support`、`open_existing_heap` 三项 `INFO`（`D3D12_FEATURE_EXISTING_HEAPS` 的回答、`D3D12_FEATURE_D3D12_OPTIONS3` 的立即写入支持位、按 64 KiB 系统内存建一个已有内存堆的结果），再提交一张名为 `d12p_hang_list` 的列表，把 4 字节的默认堆 UAV 缓冲拷进去、转到 `UNORDERED_ACCESS`、派发死循环的计算着色器；等栅栏的完成事件，上限是这里的毫秒数（取 1000～60000，缺省 10000）；读 `GetDeviceRemovedReason` 的移除原因、栅栏值与自动面包屑；按相反次序释放全部对象，再在同一适配器上新建一台设备运行一次 1024 元素的读回。不带 `-dry` 时会让 GPU 整卡复位，只能在开发板上按"上板时要核对的项"的 B 段运行；与其它组互斥，不开窗口。步骤与判据见"`-hang` 的步骤" |
| `-gva` | 对每个硬件适配器建一次 `1_0_CORE` 设备（只有计算与复制队列，不开窗口），运行 `gva_high` 与 `gva_frag` 两项：`gva_high` 按 512 MiB 一块建默认堆（`CREATE_NOT_RESIDENT`）到 5.5 GiB，地址越过首窗，地址最高的一块上做拷贝与根 SRV/UAV 的计算读回；`gva_frag` 按 1～24 MiB 建小堆到 3.9 GiB、拆掉偶数号，再建一块 `0x7E30000` 字节的上传堆，三轮。每建一块堆之前查内存，可用物理内存低于 2 GiB 时停下、本项 `SKIP reason=low_memory`；32 位进程两项 `SKIP reason=wow32`；`-warp` 时地址只记录、不判。与其余任一组互斥（向 stderr 写 `d3d12probe: -gva cannot be used with any other subcommand`，退出码 2）。步骤与判据见 [GPU 地址的测试](../../memory/gpu-va/testing.md) |
| `-dry` | 只与 `-hang` 同用：把死循环换成 4096 次的有界循环，设备不会移除；移除原因与面包屑两步按"没有移除"判（`S_OK` 与 `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE` 即 `0x887A0022`）。电脑上只用这一种写法 |
| `-remove` | 只与 `-hang -dry` 同用：有界循环执行完、读回之后调 `ID3D12Device5::RemoveDevice` 由应用移除设备，使运行时交出 DRED 输出；移除原因只打印，面包屑一步只要求取输出返回 `S_OK`，节点与计数只打印（运行时只为移除时仍未完成的 GPU 工作串节点，这时列表已执行完，可能没有节点）。电脑上与开发板上都可运行，不会让 GPU 复位 |
| `-bgp` | 对每个目标适配器按 `11_0`（建不成或给了 `-core` 时退回 `1_0_CORE`）建一次设备，依次运行后台处理四项子测试：`bgp_caps` 查 `D3D12_FEATURE_D3D12_OPTIONS6` 的 `BackgroundProcessingSupported`（只打印）；`bgp_mode` `QueryInterface` 取 `ID3D12Device6`（取不到时剩余子测试整组打 `SKIP reason=no_device6`）并调用 `SetBackgroundProcessingMode(ALLOWED, KEEP_ALL, NULL, &further)` 核对 `hr == S_OK` 且打印 `further`；`bgp_commit` 建一份计算管线状态后 `CreateEvent` 并调用 `SetBackgroundProcessingMode(ALLOWED, COMMIT_RESULTS, hEvent, &further)`、`WaitForSingleObject(hEvent, 5000)` 核对等待完成并打印建管线与等待耗时；`bgp_disable` 调用 `SetBackgroundProcessingMode(DISABLE_BACKGROUND_WORK, KEEP_ALL, NULL, NULL)` 记录 `disable_hr`、再建一份计算管线状态后恢复 `ALLOWED`（只记录，计入 `PASS`）。建不成设备时四项打 `SKIP`；不开窗口、不绘制；与其它组互斥，步骤与明细格式见"`-bgp` 的步骤" |
| `-adv` | 对每个目标适配器建一次 `11_0` 设备，运行五项：打印平铺资源、深度边界、仅 SRV 的三维平铺、采样器反馈与受保护会话六项能力；判受保护会话支持为 `NONE` 且类型数为 0；判旧版受保护会话建立失败；设空会话后核对 256 字节拷贝往返；只记录三维保留资源建立并恒计 PASS。核心级或 `-core` 时整组打 `SKIP`；不开窗口、不画任何东西。步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)的"`-adv` 的步骤" |
| `-tex` | 对每个目标适配器建一次 `1_0_CORE` 设备，查询 `D3D12_FEATURE_FEATURE_LEVELS`：最高功能等级低于 `11_0` 时纹理子测试打 `SKIP` 与等级；等级达到时查 42 个格式的 `FORMAT_SUPPORT` 与 `FORMAT_INFO`、8 个渲染目标格式在 1、2、4、8、16 采样下的 `MULTISAMPLE_QUALITY_LEVELS`，判 `R8G8B8A8_UNORM` 的三位与 4 采样质量档，再查九种纹理描述的 `GetResourceAllocationInfo`（判大小大于 0、对齐是 4 KiB、64 KiB 或 4 MiB），并打印请求 4 KiB 对齐的小纹理与带渲染目标标志的同尺寸纹理两行；再建拆九种提交纹理（判建立成功）并打印两例 `GetCopyableFootprints`，按 `ResourceHeapTier` 在同一个或三个分开的堆上放置缓冲、普通纹理与渲染目标纹理并核对同偏移的别名纹理；4、8 采样的渲染目标纹理只判建出，2、16 采样按 `MULTISAMPLE_QUALITY_LEVELS` 的回答判（回答 0 时建立须失败，非 0 时须成功）；在 UMA 设备的自定义 L0 堆上核对 256×256 纹理的 CPU 读写（不是 UMA 时打 `SKIP`）；把 1024×1024 带 11 级 mip 链的提交纹理与放置纹理各建拆 200 次，打印建出次数与句柄数、私有字节数（只打印）；为十种纹理在 CPU 侧与着色器可见的堆上写 SRV、UAV、RTV、DSV（含 mip 与层的子范围、分量映射与平面切片），拷贝一次描述符，设备未移除为通过；在着色器可见的采样器堆上写 12 种过滤、五种寻址、比较、各向异性 16、浮点与整数边框色的采样器，建一个带两个静态采样器的根签名，设备未移除为通过（整数边框色在着色器模型低于 6.7 时打 `SKIP`）；建不成设备时十五个子测试打 `SKIP`。步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute` 互斥 |
| `-draw` | 对每个目标适配器建一次 `11_0` 设备：用 64×64 的 `R8G8B8A8_UNORM` 提交纹理作渲染目标，在直接队列上录整张与两个矩形的清除（另清一次 `D32_FLOAT` 的深度模板）、左上四分之一的四边形、带条带切断的两个 16 位索引四边形、两个逐实例偏移的四边形、视口与裁剪框加混合系数的四边形、两轮深度测试与只读 DSV、两轮模板、带根常量与描述符表且中间插一次计算的两次绘制、Bundle 的建立与录制、`draw_tri` 的 200 次循环；每次画完把渲染目标转到 `COPY_SOURCE` 并拷进回读缓冲，逐像素比对，每通道容差 1；`draw_bundle_create` 在不是 WARP 的适配器上只打印各步的 `hr`、不判定；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；建不成设备时十三项打 `SKIP`。步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-qry`、`-gts`、`-gsh`、`-present`、`-dflip` 互斥 |
| `-qry` | 对每个目标适配器建一次 `11_0` 设备：在 64×64 `R8G8B8A8_UNORM` 颜色目标与 `D32_FLOAT` 深度目标上画背景与测试四边形，录遮挡、二进制遮挡与跨两段的遮挡查询，计数通过深度测试的像素；一次管线统计查询里画一个三角形再派发两组 64 线程的计算，读回 11 个计数并核对着色器写出的 128 个元素；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`，查询堆建不成时打 `SKIP reason=query_heap`；步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-gts`、`-gsh`、`-present`、`-dflip` 互斥 |
| `-gts` | 对每个目标适配器建一次 `11_0` 设备：在 64×64 `R8G8B8A8_UNORM` 渲染目标上清为黑之后画四项——一个点经几何着色器扩成 16×16 像素的四边形、按 `SV_ViewportArrayIndex` 在两个视口与两个裁剪框上各画一个四边形（几何段写视口号）、顶点段直接写 `SV_ViewportArrayIndex` 在两个视口上各画一个三角形（没有几何段，像素段按视口号取色）、以及由 `SV_ClipDistance0` 裁掉左半的全屏三角形，结果拷进回读缓冲逐像素比对；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`，带几何段的两项建不成管线状态时打 `SKIP reason=gs_pso`，顶点段写视口号的那项在设备的 1006 不报视口号一位时打 `SKIP reason=vp_rt_index_cap`，报真而建不成管线状态时在 WARP 与硬件适配器上都判 `FAIL`；步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-gsh`、`-present`、`-dflip` 互斥 |
| `-gsh` | 对每个目标适配器建一次 `11_0` 设备：前六项与 `cs_dxbc` 在 UMA 自定义堆上用计算着色器核对纹理 `Load`、堆内采样器、静态采样器、`ResourceMinLODClamp`、空描述符、`RWTexture2D` 读写与 fxc 编的 DXBC 计算着色器，经回读堆读回比对；其余五项只建图形管线状态（资源与可见性、像素系统值八项、两个阶段的 UAV 写、两个拒绝项与 DXBC 图形管线状态），不绘制。核心级（含 `-core`）或架构不是 UMA 时整组打 `SKIP`。步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-present`、`-dflip` 互斥 |
| `-present` | 对每个目标适配器建一次 `11_0` 设备，开一个 256×256 的置顶无边框窗口（底色 RGB(64,64,64)）：打印 DXGI 工厂、撕裂支持与输出的叠加回答；建四种格式、两种翻页模型、2 与 3 个缓冲的交换链，打印每个缓冲；做不呈现的 `ResizeBuffers` 256 → 192 → 256；不调用 `Present`；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；建不成设备时三项打 `SKIP`。步骤、输出行、判定与画面见[探针：图形](../probe-graphics/README.md)；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-gsh`、`-dflip` 互斥 |
| `-dflip` | 只在第一个目标适配器上建一次 `11_0` 设备，开一个铺满主显示器的置顶无边框窗口（`-size <n>` 时改为居中的 n×n 窗口，供电脑上自测）：建 `FLIP_DISCARD`、3 个缓冲、`B8G8R8A8_UNORM` 的交换链，每帧整清深灰底色、在屏幕中线上清一个每帧右移 4 像素的 48×48 绿色方块并 `Present(1, 0)`，缺省运行 20 秒（`-seconds <n>`，取 1～3600）；每秒打印一次 `IDXGISwapChainMedia::GetFrameStatisticsMedia` 的 `CompositionMode`、`PresentCount` 与这一秒里 `Present` 的 `hr`，不判直接翻转；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；建不成设备时 `dflip_run` 打 `SKIP`。步骤、输出行、判定与画面见[探针：图形](../probe-graphics/README.md)；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-gsh`、`-present` 互斥 |
| `-etw [-hold <毫秒>]` | 对每个目标适配器建一次 `11_0` 设备，建一组大小已知的采集对象：262144 字节、对齐 65536 的缓冲堆，偏移 0 与 65536 各一个 65536 字节的放置缓冲，两个 65536 字节的提交缓冲（默认堆与上传堆），一张 256×256 的 `R8G8B8A8_UNORM` 提交纹理，一个 1024 项的着色器可见描述符堆与一个 16 项的时间戳查询堆，每个对象打印大小与 GPU 地址；等 2000 毫秒之后释放一个放置缓冲，再等 `-hold` 毫秒（取 0～600000，缺省 10000，`0` 不等），最后释放全部对象；再在直接命令列表与直接队列上各调一遍 `BeginEvent`、`SetMarker` 与 `EndEvent`，列表的两次标记之间录一次 256 字节的拷贝并执行、等栅栏。适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；看门狗缺省 60000 毫秒，`-hold` 更大时取 `-hold` 加 30000 毫秒；不开窗口、不画任何东西。步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)的"`-etw` 的步骤"；与其余任一组（`-handletypes` 除外）同给时按参数错误处理 |
| `-tools` | 对每个目标适配器建一次 `11_0` 设备，只记录抓帧与回放工具能取的接口与能力：`tools_caps` 查 `D3D12_FEATURE_D3D12_OPTIONS20` 的 `RecreateAtTier` 与 `D3D12_FEATURE_APPLICATION_SPECIFIC_DRIVER_STATE` 的 `Supported`（只记录，恒 `PASS`）；`tools_ifaces` 在设备上取 `ID3D12DeviceTools` 与 `ID3D12DeviceTools1`、经 `D3D12GetInterface` 取 `ID3D12Tools1`、在 65536 字节提交缓冲上取 `ID3D12PageableTools` 并调 `GetAllocation`，打印范围与 `GetGPUVirtualAddress` 是否相同（只记录，恒 `PASS`）；`tools_asds` 取应用特定驱动状态的数据块大小、前 32 字节与 `GetApplicationSpecificDriverBlobStatus` 的取值，能力报告支持时核对匹配标识兼容与状态 `NOT_SPECIFIED`，不支持时打 `SKIP reason=asds_not_supported`；`tools_asds_set` 在能力报告支持时起三个子进程，在建设备之前交回同一数据块、GUID 不同的数据块或不交，核对新设备上的状态依次为 `USED`、`IGNORED`、`NOT_SPECIFIED`（要开发者模式，交回一步失败时打 `SKIP reason=developer_mode`）；`tools_recreate` 在 `RecreateAtTier` 为 1 时释放第一台设备，经 `ID3D12DeviceFactory` 与 `ID3D12Tools1::ReserveGPUVARangesAtCreate` 预留一个提交缓冲的分配范围、建第二台设备、`SetNextAllocationAddress` 后建同样的缓冲并核对地址相同，为 0 时打 `SKIP reason=recreate_at_tier_0`，取工厂或建设备失败（开发者模式未开）时打 `SKIP reason=developer_mode hr=<码>`。适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；不开窗口、不画任何东西。步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)的"`-tools` 的步骤"；与其余任一组（`-handletypes` 除外）同给时按参数错误处理 |
| `-share` | 对每个目标适配器建一次 `11_0` 设备：打印共享的三项能力（`CrossNodeSharingTier`、`CrossAdapterRowMajorTextureSupported`、`SharedResourceCompatibilityTier`，只打印、不判），再把带 `SHARED` 标志的堆、缓冲与纹理按可继承的 NT 句柄交给一个子进程打开、读回逐字节比对——父进程建对象、经上传堆写图样、等队列完成后 `CreateSharedHandle` 取句柄并起子进程，子进程按同一 LUID 适配器自建设备与队列、`OpenSharedHandle`、读回比对，限时 `-t`（缺省 60000 ms），父进程等子进程退出才释放；`share_tex_fmt` 三种格式各起一次子进程；`share_cross_adapter` 只记录跨适配器堆、缓冲与行主序纹理四步的 `hr`、恒 `PASS`。适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；建不成设备时十二项打 `SKIP`；不开窗口、不画任何东西。步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-qry`、`-gts`、`-gsh`、`-present`、`-dflip`、`-cache`、`-hang`、`-sharefence` 与视频组互斥 |
| `-sharefence` | 对每个目标适配器建一次 `11_0` 设备，测共享栅栏的互发互等：`fence_child` 两轮（明细 `item=cpu` 与 `item=queue`）各建一个共享栅栏（初值 0）与共享提交缓冲、取两个可继承的 NT 句柄起一个子进程（内部参数 `-sharefencechild`；子进程按同一 LUID 适配器自建设备与队列、打开栅栏与缓冲、`Wait(1)`、录一条把图样写进共享缓冲的拷贝、`Signal(2)`，限时 `-t`，缺省 60000 ms），父进程发 1（cpu 轮经 CPU 侧的 `ID3D12Fence::Signal`，queue 轮经 `ID3D12CommandQueue::Signal`）、等栅栏到 2 后把共享缓冲拷进回读堆按种子比对；`fence_11_to_12` 与 `fence_12_to_11` 在本进程内让 D3D11（`LoadLibraryA("d3d11.dll")` 动态取、建在同一 LUID 适配器上，接口到 `ID3D11Device5` 与 `ID3D11DeviceContext4`）与 D3D12 互开共享栅栏互发互等，发信号的一方发 1 之前等 300 毫秒、等待之后的拷贝不得已完成，发 1 之后拷贝须在 5 秒内完成且读回与图样一致；`fence_cross_adapter` 只记录带 `SHARED_CROSS_ADAPTER` 标志的建栅栏 `hr`、恒 `PASS`。适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；两项互开在取不到 D3D11 的栅栏接口时打 `SKIP` 与 `reason=no_d3d11_fence`；建不成设备时四项打 `SKIP`；不开窗口、不画任何东西。步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)；与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-tex`、`-gfx`、`-draw`、`-qry`、`-gts`、`-gsh`、`-present`、`-dflip`、`-cache`、`-share`、`-hang` 与视频组互斥 |
| `-on12` | 对每个目标适配器建一次 `11_0` 设备与直接队列，经 `D3D11On12CreateDevice`（运行时经 `LoadLibraryA("d3d11.dll")` 取）建 D3D11 设备，运行 `on12_device`、`on12_clear`、`on12_wrapped`、`on12_draw`、`on12_compute` 与 `on12_query` 六项：实建功能等级与线程查询；256×256 清屏后读回；D3D12 纹理经 `CreateWrappedResource` 包成 D3D11 渲染目标、清除后由 D3D12 拷回读；DXBC 画一个覆盖中心的三角形并读中心与角像素；DXBC 计算段写 256 个 `3*i+1`，判每个元素与总和 98176；事件与时间戳不连续查询在 5 秒内完成。前一项失败时后面的项打 `SKIP` 与 `reason=<前一项名>`；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；建不成 D3D11 一侧时 `on12_device` 判 `FAIL`，其余五项打 `SKIP` 并写 `reason=on12_device`；不开窗口、不画到屏幕。步骤、输出行与判定见[探针：图形](../probe-graphics/README.md)的"`-on12` 的步骤"；与其余任一组同给时按参数错误处理 |
| `-tile [-t <毫秒>]` | 对每个硬件适配器按 `11_0` 建一次设备与直接队列（可用 `-warp`、`-core`，看门狗缺省 60000 毫秒可由 `-t` 改），先查 `tile_caps` 平铺能力（`TiledResourcesTier` 为 0 时余下十六项打 `SKIP reason=tier`），再核 200000 字节保留缓冲与四张保留纹理的 `GetResourceTiling`、经 `UpdateTileMappings`（含 `NULL`、`SKIP`、`REUSE_SINGLE_TILE`）写入图样并读回比对、两块堆映射同一资源与 `CopyTileMappings` 拷映射后读回；适配器最高只到核心级或给了 `-core` 时整组打 `SKIP` 并写 `reason=core_level`；不开窗口、不画到屏幕，写入只限本程序建的资源与堆。步骤、输出行与判定见[探针：12_x](../probe-12x/README.md#子命令%20-tile)；与其余任一组开关互斥 |
| `-vcaps` | D3D12 视频能力：对每个硬件适配器建一次设备（先 `11_0`，建不成再 `1_0_CORE`），QI `ID3D12VideoDevice`，运行 `vcaps_device`、`vcaps_area`、`vcaps_decode`、`vcaps_process`、`vcaps_misc`、`vcaps_encode_h264`、`vcaps_encode_hevc`、`vcaps_repeat` 八项；只调 `CheckFeatureSupport` 与 `QueryInterface`，另建一张视频编码命令列表。可带 `-Luid <高>:<低>` 与五个 `-expect-*`。步骤、输出行与判定见 [D3D12 视频探针](../../../video/testing/d3d12probe-video/README.md)；与其它组开关、`-warp`、`-core` 互斥 |
| `-vdec` | D3D12 视频解码：设备与 `-vcaps` 相同，用解码探针的内置码流解 `vdec_h264`、`vdec_hevc`、`vdec_hevc10`、`vdec_vp9`、`vdec_vp9p2`、`vdec_av1`、`vdec_av1_10bit`、`vdec_offset` 八项，每帧读回与向量的 CRC32 或 MD5 比。可带 `-Luid <高>:<低>` 与解码的三个 `-expect-*`。步骤、输出行与判定见 [D3D12 视频探针](../../../video/testing/d3d12probe-video/README.md)；与其它组开关、`-warp`、`-core` 互斥 |
| `-venc` | D3D12 视频编码：设备与 `-vcaps` 相同，运行 `venc_h264_cqp`、`venc_h264_cbr`、`venc_hevc_cqp`、`venc_hevc_cbr`、`venc_nonref` 五项：探针写参数集，建编码器在一条编码队列上编码、在另一条上解析元数据，编出的码流在同一适配器上经 `-vdec` 的解码路径解码读回，逐帧比三个平面的 PSNR。可带 `-Luid <高>:<低>` 与编码的两个 `-expect-*`。步骤、输出行与判定见 [D3D12 视频探针](../../../video/testing/d3d12probe-video/README.md)；与其它组开关、`-warp`、`-core` 互斥 |
| `-vproc` | D3D12 视频处理：设备与 `-vcaps` 相同，运行 `vproc_nv12_bgra_601`、`vproc_nv12_bgra_709`、`vproc_full_range`、`vproc_scale`、`vproc_rotate_mirror`、`vproc_rect_bg`、`vproc_p010_in`、`vproc_yuy2_in`、`vproc_ayuv_in`、`vproc_rgb_in`、`vproc_nv12_out`、`vproc_alpha_blend`、`vproc_bob`、`vproc_procamp` 十四项：8×8 平坦块的图样经视频处理器的 `ProcessFrames1` 处理，读回后逐块中心与 CPU 参照比。可带 `-Luid <高>:<低>`。步骤、输出行与判定见 [D3D12 视频探针](../../../video/testing/d3d12probe-video/README.md)；与其它组开关、`-warp`、`-core` 互斥 |
| `-vaux` | D3D12 视频的队列与辅助命令：设备与 `-vcaps` 相同，运行 `vaux_queue`、`vaux_wbi`、`vaux_timestamp`、`vaux_decode_stats`、`vaux_resolve`、`vaux_predication` 六项：三类视频队列的执行与栅栏、`WriteBufferImmediate`、一帧工作前后的时间戳、解码统计查询、查询再解析到非零偏移、`SetPredication`。可带 `-Luid <高>:<低>` 与 `-expect-h264`（本驱动上给了 `off` 时两项解码统计打 `SKIP`）。步骤、输出行与判定见 [D3D12 视频探针](../../../video/testing/d3d12probe-video/README.md)；与其它组开关、`-warp`、`-core` 互斥 |
| `-vpure` | D3D12 视频组的纯逻辑核对，不建设备；可与 `-vcaps`、`-vdec`、`-venc`、`-vproc`、`-vaux` 同给。见 [D3D12 视频探针](../../../video/testing/d3d12probe-video/README.md) |
| `-warp` | 与 `-caps` 相同，只测 WARP 适配器（`IDXGIFactory4::EnumWarpAdapter`），用于电脑上的自测。DXCore 的枚举行仍按四个属性各取一次完整列表；建设备的调用里，DXCore 侧只落在 LUID 与 WARP 适配器相同的适配器上。与 `-device`、`-devloop`、`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-bgp` 或 `-tex` 同用时只测 WARP 适配器 |
| `-core` | 与 `-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute`、`-bgp` 同用：把每个适配器都按最高只到核心级处理，各组选核心级的写法（见"核心级设备上运行时多出的校验"；`-bgp` 改为直接按 `1_0_CORE` 建设备）。用于在电脑上的 WARP 上运行这些写法；运行时不因这个开关拒绝任何调用，带 `reason=core_level` 的行此时只表示选了核心级的写法 |
| `-h` | 打印用法与画面说明 |

- 除 `-present`、`-dflip` 外，程序不开窗口，不在屏幕上绘制任何内容；这两个子命令的画面见[探针：图形](../probe-graphics/README.md)的"探针的画面"。
- `-hang` 与除 `-dry`、`-remove` 之外的组开关互斥；`-dry` 只与 `-hang` 同用；`-remove` 只与 `-hang -dry` 同用，否则向 stderr 写 `-remove requires -hang -dry` 并以退出码 2 结束。`-warp` 不带 `-dry` 时整组打一行 `SKIP reason=warp_needs_dry`，不建设备；硬件适配器不带 `-dry` 时建设备之后查进程里有没有装载 `rk3588gpu_umd12.dll`，没有时释放设备并打一行 `SKIP reason=not_this_driver`，不派发。
- `-agility <目录>` 与 `-agilityver <n>` 是全局选项，作用于每组自己建设备的子命令：经 `ID3D12SDKConfiguration1::CreateDeviceFactory(<n>, <目录>)` 取 `ID3D12DeviceFactory`，再由工厂的 `CreateDevice` 建设备。指定的运行时装不上时，每个适配器在第一次为它建设备时写一行 `D12P-MEM a<序号> agility path=<目录> ver=<n> config_hr=0x<8 位> factory_hr=0x<8 位> device_hr=0x<8 位>`，没有走到的步骤写 `0x80004005`；建设备的调用返回该行记录的返回值，不退回系统运行时。只给其中一个时按参数错误处理（退出码 2）。说明见[探针：图形](../probe-graphics/README.md)的"子命令"一节。
- 程序只读：不改注册表，不写驱动库目录。`-device`、`-devloop` 只建拆设备；`-mem` 只建拆堆、缓冲与各项 GPU 拷贝用的复制队列、分配器与命令列表，`mem_gpu_upload` 判定用的缓冲无法创建时另建拆一次直接队列判断设备是否核心级，建完即拆；`-pso` 只建拆根签名与计算管线状态，建完即拆；`-queue` 只建拆队列与栅栏，建完即拆；`-bind` 建拆描述符堆与两块缓冲，写入视图并拷贝描述符，再对描述符堆调用 `MakeResident` 与 `Evict`，用完即释放；`-cmd` 只建拆队列、命令分配器、命令列表、查询堆与缓冲，建完即拆；`-compute` 只建拆队列、命令分配器、命令列表、描述符堆、缓冲、查询堆、命令签名、根签名与计算管线状态，写入只落在本程序自建的 UAV 缓冲上，建完即拆；`-hang` 只建拆设备、队列、分配器、命令列表、UAV 缓冲、栅栏与事件，写入只落在本程序自建的 UAV 缓冲上，用完即释放，再新建一台设备做一次读回；`-tex` 建拆提交纹理、堆、放置纹理、描述符堆、采样器与根签名，在自建的自定义堆上的纹理上写固定图样再读回，建完即拆。映射与写入只落在本程序自己建的分配上，写进去的是固定图样；不改驱动库与其它进程的内存。
- 标准输出按行写出：每行输出（含分几次 `printf` 拼出的行）在行尾刷新一次，一次写调用交给系统。原因：开发板上探针的标准输出与标准错误进同一个管道，驱动的 `MESA:` 等日志行经标准错误即时写出；C 运行库对写进管道的标准输出整块缓冲，块的边界落在行中间时，一行输出被驱动的日志行拆成两段。C 运行库没有行缓冲，`_IOLBF` 与整块缓冲相同 [网页: https://learn.microsoft.com/en-us/cpp/c-runtime-library/reference/setvbuf]；设成不缓冲（`_IONBF`）时，写进管道的标准输出逐字符写出（电脑上实测：经管道读到 1 字节的数据块与在行中间结束的数据块），一行仍可被拆开。程序因此保留 64 KiB 的整块缓冲，由自身的输出函数在行尾刷新。

## 子测试的运行与换设备

`-mem`、`-pso`、`-queue`、`-bind`、`-cmd`、`-compute` 与 `-tex` 各是一张子测试表，由同一个运行器（`d12p_run_group`）运行：

1. 对每个目标适配器按 `1_0_CORE` 建一次设备，打印 `D12P-CREATE` 行。建不成设备时表里每个子测试各打一行 `TEST <测试名> SKIP a<序号> hr=<建设备的返回值>`。
2. 在设备上查一次能力，打印一行 `D12P-DEV a<序号> caps …`：`max_fl` 是 `D3D12_FEATURE_FEATURE_LEVELS` 的最高等级，`binding_tier` 是 `D3D12_FEATURE_D3D12_OPTIONS` 的资源绑定层级，`custom_heap` 是 `D3D12_FEATURE_D3D12_OPTIONS19` 的 `ComputeOnlyCustomHeapSupported`，三个 `*_hr` 是各次查询的返回值；`core=1` 表示各组按"适配器最高只到核心级"选期望与写法，`forced_core=1` 表示这是 `-core` 指定的。
3. 依次运行子测试。每个子测试开始前调用 `GetDeviceRemovedReason`：
   - 返回 `S_OK` 时直接运行。
   - 不是 `S_OK` 时，打印 `D12P-DEV a<序号> device removed by <上一个运行过的子测试> reason=0x<移除原因>`，释放这台设备，再建一台新设备，打印 `D12P-DEV a<序号> device recreated for <本子测试> refs=<旧设备最后一次 Release 的返回值> hr=0x<建设备的返回值> removed=0x<新设备的移除原因> us=<微秒>`，重新查能力并再打印一行 `caps`，然后运行。设备在第一个子测试之前就已移除时，`<上一个运行过的子测试>` 写 `create`。
   - 换不出可用的设备（建设备失败，或新设备已是移除状态）时，本子测试记 `FAIL`，原因是 `no usable device after <上一个子测试>: recreate hr=… removed=…`；下一个子测试开始前再试一次，这时没有旧设备可释放，`refs=-`。
4. 最后一个子测试之后设备是移除状态时，也打印一行 `device removed by <最后一个子测试>`。

- 原因：建视图一类入口没有返回值，运行时拒绝调用或驱动的创建入口返回 `E_INVALIDARG` 时，运行时把设备标成已移除，这台设备上此后的调用一律返回 `0x887a0005`。换设备之后，一个子测试让设备被移除只影响它自己的结果。
- 各子测试只在自己内部建拆对象，设备之外没有跨子测试的对象，换设备时只需重新查能力。
- `refs` 不为 0 表示还有对象引用着旧设备。运行时对同一适配器只保留一台设备：旧设备没有销毁时 `D3D12CreateDevice` 返回 `0x887a0005`（电脑上 WARP 实测：对已移除的设备多留一个引用，其后五个子测试的换设备都返回这个值）。

## 核心级设备上运行时多出的校验

适配器的最高功能等级是 `D3D_FEATURE_LEVEL_1_0_CORE`（`0x1000`）时，运行时在调用驱动之前多做下面的校验。判的是驱动报的最高等级，不是建设备时请求的等级：电脑上的 WARP 最高等级在 `12_0` 以上，按 `1_0_CORE` 建出的设备不受这些校验约束。依据：x64 版 `D3D12Core.dll` 10.0.26100.9549，电脑上反汇编；引号里是运行时的校验信息原文。开发板的运行时是 ARM64 版，没有反汇编，下面的条件与开发板实测相符。

| 入口 | 校验（不满足的后果） | 对 `1_0_GENERIC` | 探针的处理 |
|---|---|---|---|
| `CreateShaderResourceView`、`CreateUnorderedAccessView`（缓冲维度） | 视图不是原始视图（没有 `RAW` 标志）且 `StructureByteStride` 为 0，即类型化缓冲视图，一律拒绝，资源为空时也拒绝："do not support typed buffer views.  Only raw and structured buffer views are supported."（设备移除，`0x887a0001`） | UAV 相同；SRV 不查 | `bind_views` 槽位 5、6 不建；槽位 8、9 与 `-compute` 的各处改用结构化或原始视图；`compute_table` 的类型化一轮与 `compute_clear` 的三种类型化格式不做 |
| 同上 | 资源不为空、资源不在默认堆上、驱动又没有报 `ComputeOnlyCustomHeapSupported` 时拒绝："only support creating shader resource views on resources created from default heaps."与 UAV 的同一句（设备移除） | UAV 相同；SRV 不查 | 探针的 SRV 与 UAV 都建在默认堆的缓冲上，不受影响 |
| 同上 | 结构化视图且资源不为空时，`StructureByteStride` 须是 2 或 4 的倍数；为 2 时 `FirstElement` 与 `NumElements` 须是偶数（设备移除） | UAV 相同；SRV 不查 | 探针的步长是 4 与 16 |
| `CreateConstantBufferView` | 没有核心级的校验。各等级相同的三条：`BufferLocation` 与 `SizeInBytes` 是 256 的倍数，`SizeInBytes` 不超过 65536 | 相同 | 槽位 0（上传堆缓冲的地址）与槽位 10 仍然建 |
| `GetGPUVirtualAddress`（地址在建资源时决定） | 缓冲不在默认堆上、驱动又没有报 `ComputeOnlyCustomHeapSupported` 时，地址是 0，运行时不调驱动 | 不查 | `bind_views` 与 `compute_root` 判上传堆缓冲的地址非 0 |
| `CreateHeap`、`CreateCommittedResource` 的堆属性 | 驱动没有报告 `ComputeOnlyCustomHeapSupported` 时拒绝 `D3D12_HEAP_TYPE_CUSTOM`（`E_INVALIDARG`，设备不移除）；报告了时交给驱动。另在驱动没有报 `L1MemoryFullyCpuAccessible`（1080，运行时据此回答 `D3D12_FEATURE_D3D12_OPTIONS16` 的 `GPUUploadHeapSupported`）时拒绝 `D3D12_HEAP_TYPE_GPU_UPLOAD`；拒绝堆标志 `DENY_BUFFERS`、`HARDWARE_PROTECTED`、`ALLOW_SHADER_ATOMICS`，不带 `SHARED_CROSS_ADAPTER` 的 `ALLOW_DISPLAY`，以及驱动没有报 `ComputeOnlyWriteWatchSupported` 时的 `ALLOW_WRITE_WATCH` | 相同 | `mem_heap` 按 `ComputeOnlyCustomHeapSupported` 决定判不判自定义堆；`mem_placed` 用上传堆；`mem_gpu_upload` 按它选期望与判定；不支持时也建一次，核对运行时拒绝；`mem_write_watch` 与 `mem_manual_track` 列出建堆的结果，无法创建时只打印；`mem_heap` 等其余各项的堆标志只用 `ALLOW_ONLY_BUFFERS` |
| `CreateDescriptorHeap` | 只收 `CBV_SRV_UAV` 一类，采样器、RTV 与 DSV 堆拒绝（`E_INVALIDARG`） | 相同 | `bind_heaps`、`bind_resident` 不判采样器、RTV 与 DSV 堆 |
| `CreateQueryHeap` | 类型只收 `TIMESTAMP`（1）与 `VIDEO_DECODE_STATISTICS`（4），其余拒绝（`E_INVALIDARG`），含 `COPY_QUEUE_TIMESTAMP`（5） | 相同 | `cmd_ts` 复制队列一轮按 `CopyQueueTimestampQueriesSupported` 决定做不做 |
| `CreateRootSignature` | 不收静态采样器、采样器范围与范围标志 `DESCRIPTORS_STATIC_KEEPING_BUFFER_BOUNDS_CHECKS` | 未查 | 探针的根签名都不用这三项 |
| 建资源 | 维度只收缓冲与二维纹理 | 相同 | `-compute` 只建缓冲；纹理归[探针：图形](../probe-graphics/README.md) |
| 另外三处入口 | 以 "This operation is not supported on a core or generic device." 拒绝。没有认定是哪三个入口；上述各行的校验函数（SRV、UAV、CBV、堆、描述符堆、查询堆）都不是它们 | 相同 | 开发板上探针各子测试没有遇到这条信息对应的拒绝 [推断] |

探针在核心级设备上的两条通则。除 `-queue` 的 `que_create` 之外，各组判定用的调用都按它们写；`que_create` 在 `1_0_CORE` 设备上另建一次直接队列，只打印返回值、不判定。

- 只建计算与复制队列，不建直接队列："Compute and copy queues only (no 3D, video, etc. queues)." [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/core-feature-levels.md:71]。GPU 拷贝用复制队列：缓冲在复制队列上同样从 `COMMON` 隐式提升为 `COPY_SOURCE` 或 `COPY_DEST`，执行完衰减回 `COMMON` [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/using-resource-barriers-to-synchronize-resource-states-in-direct3d-12.md:96、102-126、140-143]，不必另加屏障。开发板实测：`1_0_CORE` 设备上为拷贝建直接队列时运行时回 `0x80070057`，驱动日志 `pfnCreateCommandQueue` 0 行，请求没有到驱动。
- 无序访问只用默认堆上的资源："UAV/CBV descriptors can only be made on resources from default heaps" [参考: ext-src/ms-win32-direct3d12/desktop-src/direct3d12/core-feature-levels.md:57]。这一句只规定描述符，没有写在非默认堆上带 `ALLOW_UNORDERED_ACCESS` 建资源是否被拒；开发板实测运行时对带该标志的 64 KiB `GPU_UPLOAD` 缓冲回 `0x80070057`，请求没有到驱动。非默认堆上判定用的资源不带该标志；带标志的一次只打印 `hr`、不判定（`judged=0 reason=core_level_uav`）。

- `ComputeOnlyCustomHeapSupported` 是驱动对能力 1081 的回答 [SDK: um/d3d12umddi.h:12464-12468]，应用经 `D3D12_FEATURE_D3D12_OPTIONS19` 读到 [SDK: um/d3d12.h:2828]。运行时在四处读同一个存值：缓冲地址、SRV、UAV 与建堆的自定义堆一条。"应用读到的就是这个存值"是推断：反汇编没有核对 `CheckFeatureSupport` 这一项的取数。
- 类型化缓冲视图被拒是开发板上 `compute_table` 设备移除的原因：它的四个视图都在默认堆的缓冲上，原始 UAV 两个、步长 4 的结构化 SRV 一个都合规，只有槽位 3 的 `R32_UINT` 类型化 UAV 不合规。开发板实测：`test=compute_table stage=views removed=0x887a0001`，驱动日志没有拒绝行。
- 命令列表的录制入口（`ClearUnorderedAccessViewUint`、`ExecuteIndirect`、屏障等）里没有查到按核心级拒绝的校验信息；查法是在运行时的全部字符串里找核心级与普通级的校验信息，再找引用它们的代码。没有专用信息、只用通用错误码的拒绝查不到。

## `-caps` 的步骤

1. 打印进程的架构（原生 ARM64、x64 模拟或 x64）与系统版本。
2. 用 DXGI 枚举适配器，打印名称、厂商号、设备号、LUID 与软件适配器标志。
3. 用 DXCore 按四个属性各列一次适配器：D3D11 图形、D3D12 图形、D3D12 核心计算、D3D12 通用机器学习 [SDK: um/dxcore_interface.h:232-235]。
4. 对每个适配器，经 `D3DKMTOpenAdapterFromLuid` 打开，用 `D3DKMTQueryAdapterInfo` 的 `KMTQAITYPE_UMDRIVERNAME` 依次查询 `KMTUMDVERSION_DX9`～`KMTUMDVERSION_DX12` 四项 [SDK: shared/d3dkmthk.h:1830-1845]，打印文件名或状态码。
5. 对每个 DXGI 适配器，按 `1_0_CORE`（`0x1000`）、`1_0_GENERIC`（`0x100`）、`11_0`、`12_0` 四个功能等级各调用一次 `D3D12CreateDevice` [SDK: um/d3dcommon.h:96-97]；对每个 DXCore 适配器，按 `1_0_CORE` 调用一次。每次调用前后用 `LdrRegisterDllNotification` 登记与注销 DLL 装载通知，打印期间装载与卸载的 DLL [网页: https://learn.microsoft.com/en-us/windows/win32/devnotes/ldrregisterdllnotification]。
6. 建出设备时，调用 `CheckFeatureSupport` 打印最高功能等级、资源绑定层级、最高着色器模型（从 6.8 往下试）、UMA 与分块渲染两项，然后释放设备。
7. 列出进程里名字以 `rk3588gpu_umd` 开头的模块，以及 `D3D12Core.dll`、`d3d10warp.dll`。

- 建设备失败是被测结果，不计为失败。`fail` 只计探针自身的错误，例如枚举接口失败、参数错误。

## `-device` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器。目标是硬件适配器（`DXGI_ADAPTER_FLAG_SOFTWARE` 为 0 的适配器）；给 `-warp` 时目标只有 WARP 适配器。打印每个目标适配器的 `D12P-ADAPTER` 行，序号从 `a1` 起。
3. 对每个目标适配器按 `1_0_CORE`、`1_0_GENERIC` 各调用一次 `D3D12CreateDevice`，打印 `D12P-CREATE` 行，含期间装载与卸载的 DLL 与该次建设的耗时 [网页: https://learn.microsoft.com/en-us/windows/win32/devnotes/ldrregisterdllnotification]。
4. 建出设备时依次调用 `CheckFeatureSupport` 的十项，各打印一行 `D12P-FEAT`；再打印一行 `D12P-DEVOBJ`，随后释放设备。查询的十项见 [reference.md](reference.md)。
5. 对每个在第 3 步建出过设备的适配器，取第一个建出的等级：先建拆一次预热，记下进程的句柄数与私有内存；再按 `-loop` 的次数建拆；再记一次。打印 `D12P-LOOP`，并判 `device_loop`。
6. 列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 第 3 步一次也没建出设备的适配器不做第 5 步。
- 一个目标适配器也没有时，程序向 stderr 写一行原因，`RESULT` 的 `fail` 加 1。

## `-devloop` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器，目标与 `-device` 相同：硬件适配器；给 `-warp` 时只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器按 `1_0_CORE` 建拆设备：先建拆一次预热，取一次进程的句柄数与私有字节数；再建拆 `-devloop` 的次数；再取一次。打印 `D12P-DEVLOOP`，并判 `devloop`。
4. 列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 预热那一次不计入 `ok`，两次取值也都在预热之后。当第一次建设备会装载 `D3D12Core.dll` 与驱动的用户态模块时，把这一次计入前后差值会被读成内存增长。因此，预热只用于让模块装载与运行时缓存先完成。
- 前后差值只打印，不判定增长。模块装载与堆缓存使差值在数百 KB 内抖动。判定条件只有建出次数，差值留给人工与同一进程的其它次数对照。
- 一个目标适配器也没有时，程序向 stderr 写一行原因，`RESULT` 的 `fail` 加 1。

## `-mem` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器，目标与 `-device` 相同：硬件适配器；给 `-warp` 时只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器按 `1_0_CORE` 建一次设备，打印 `D12P-CREATE` 行（含耗时）。
4. 建出设备时先查一次适配器的最高功能等级（`D3D12_FEATURE_FEATURE_LEVELS`），再依次运行二十个子测试，各打印明细行与一行 `TEST`。明细行的前缀是 `D12P-MEM`。紧密放置对齐的四项依赖运行时的特性 54，步骤、输出行与期望值见[紧密放置对齐的测试](../../textures/tight-alignment/testing.md)的"开发板上的检查"一节：
   - `mem_heap`：五种堆（默认、上传、回读、自定义 L0 写合并、自定义 L0 写回）各按 64 KiB 与 4 MiB 对齐建一次，打印 `kind`、`align`、`size` 与 `hr`，建出即拆。堆的标志是 `ALLOW_ONLY_BUFFERS`：资源堆层级 1 的适配器必须声明堆能放的类别，层级 2 也接受。每行末尾写 `judged=<0|1>`。适配器最高只到核心级、且 `D3D12_FEATURE_D3D12_OPTIONS19` 的 `ComputeOnlyCustomHeapSupported` 为假（或查询失败）时，两种自定义堆的四行仍然调用并打印 `hr`，不判定（`judged=0 reason=core_level`）：运行时在调用驱动之前拒绝自定义堆，返回值不反映驱动（条件见"核心级设备上运行时多出的校验"）。该项为真时运行时把自定义堆交给驱动，四行仍然判定（`judged=1`）。最高等级查询失败时十行都判定，每行末尾再写查询的返回值 `fl_hr=0x<8 位>`。
   - `mem_alloc_info`：缓冲 1、65536、65537 字节的 `GetResourceAllocationInfo`，打印大小与对齐。
   - `mem_gva`：建两个 64 KiB 提交缓冲，打印各自的 GPU 地址与建设的返回值。
   - `mem_upload`：建一个 64 KiB 的上传堆提交缓冲，映射写入图样、解除映射，再映射读回逐字节比对，打印两次映射的返回值与不一致的字节数。
   - `mem_map_write_thread`：上传堆的 64 KiB 提交缓冲映射一次（写范围为整块），起一个工作线程在这个映射指针上反复写整块图样，主线程同时把这块拷进回读堆并等栅栏完成；线程还在写时那一趟的比对结果只打出来（`concurrent_mismatch`），不作判据。随后停线程并等它结束，再拷一次作判据：`after_hr` 为 0（5000 ms 内等到栅栏，`timed_out=0`）、`readmap_hr` 为 0、`mismatch=0` 为通过。这一项把 CPU 侧的写与提交（含 `PANVK_DEBUG=trace` 的 trace 记录）并发起来，补的是 `-mem` 上曾出现的进程崩溃缺的一项；同一个子测试再在 `PANVK_DEBUG=trace` 下跑一次，看进程是否稳。
   - `mem_readback`：回读堆的提交缓冲同上。本项只核对映射往返；GPU 侧的写回由同组的 `mem_gpu_upload` 与 `-queue` 的子测试核对。
   - `mem_placed`：建一个 128 KiB 的 CPU 可映射堆，在偏移 0 与 64 KiB 各放一个 64 KiB 缓冲，打印两个地址与差值；再在同一偏移放两个缓冲，经映射写第一个、读第二个并比对。堆是自定义 L0 写合并堆，放置缓冲的初始状态是 `COMMON`，明细行末尾写 `heap=custom_wc`。适配器最高只到核心级时不用自定义堆，改用上传堆：本项核对的是放置，自定义堆建不建得出由 `mem_heap` 核对，因此不随 `ComputeOnlyCustomHeapSupported` 改变（CPU 页属性与内存池留 `UNKNOWN`，标志仍是 `ALLOW_ONLY_BUFFERS`），放置缓冲的初始状态是 `GENERIC_READ`（上传堆上的资源只接受这一个初始状态 [网页: https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_heap_type]），明细行末尾写 `heap=upload`。两种堆的判法相同。
   - `mem_resident`：上传堆的 64 KiB 提交缓冲写入图样后调用设备的 `Evict` 与 `MakeResident`，再映射读回比对，打印两个调用的返回值。
   - `mem_budget`：建 64 MiB 堆前后各查一次 `IDXGIAdapter3::QueryVideoMemoryInfo` 的本地与非本地两段，打印 `Budget` 与 `CurrentUsage`；取值只打印，不判定。
   - `mem_tight_caps`：调 `CheckFeatureSupport` 的特性 54（紧密放置对齐），每个适配器总打一行 `D12P-MEM a<序号> test=mem_tight_caps runtime_hr=0x<8 位> driver_tier=<等级或 none> sdk=<导出的 D3D12SDKVersion 或 none>`：`runtime_hr` 是运行时 `CheckFeatureSupport` 的返回值，`driver_tier` 是驱动经运行时回答的 `SupportTier`（查询失败时为 `none`），读者据此分开"运行时不认得特性 54"与"驱动回答等级 0"；`SupportTier` 为 1 及以上为通过。查询失败时本项与其余三个紧密对齐项各打一行 `TEST <测试名> SKIP a<序号> reason=runtime_no_feature_54 hr=0x<8 位>`；查询成功而 `SupportTier` 为 0 时各打一行 `TEST <测试名> SKIP a<序号> reason=runtime_tight_alignment_tier_0 tier=0`。两种情形下后三项都不再建资源。
   - `mem_tight_info`：对紧密缓冲 `Width` 1、100、256、257、65537 各查一次 `GetResourceAllocationInfo`，每行 `D12P-MEM a<序号> test=mem_tight_info width=<宽> size=<字节> align=<对齐>`；对齐都是 256，大小依次为 256、256、256、512、65792；同一描述再查一次，两次相同。不带标志的 `Width=100` 另打一行作对照，大小与对齐都是 65536，行末写 `tight=0`。
   - `mem_tight_placed`：在一个 64 KiB 的默认堆缓冲堆上按偏移 0、256、65280 各放一块 `Width=100` 的紧密缓冲，明细行打印三个 GPU 地址与差 `delta01=256 delta12=65024`；三段各经上传缓冲写入图样、用复制队列拷进放置缓冲，再拷进回读缓冲逐字节比对，行末的 `mismatch0`、`mismatch1`、`mismatch2` 都为 0 为通过。
   - `mem_tight_tex`：对二维 64×64 `R8G8B8A8_UNORM` 的紧密纹理、带渲染目标标志的同一描述与不带标志的同一描述各查一次分配信息，每项一行 `D12P-MEM a<序号> test=mem_tight_tex item=<tight|tight_rt|plain> w=64 h=64 fmt=R8G8B8A8_UNORM size=<字节> align=<对齐>`；`tight` 与 `plain` 的对齐是 4096，`tight_rt` 是 65536，大小只打印。
    - `mem_heap_caps`：依次查 `D3D12_FEATURE_ARCHITECTURE1`、`D3D12_FEATURE_EXISTING_HEAPS`、`D3D12_FEATURE_D3D12_OPTIONS16`、`D3D12_FEATURE_D3D12_OPTIONS17`、`D3D12_FEATURE_D3D12_OPTIONS19`、`D3D12_FEATURE_D3D12_OPTIONS20`，每项打印查询的返回值与字段（`uma`、`ccuma`、`existing`、`gpu_upload`、`manual_track`、`co_custom`、`co_write_watch`），查询失败的一项字段为 -1；`ARCHITECTURE1` 查询成功即通过，其余五项只打印。取值存进本组的一份静态变量，后三个子测试按它选期望。
    - `mem_gpu_upload`：调 `GetCustomHeapProperties(0, D3D12_HEAP_TYPE_GPU_UPLOAD)` 取 `CPUPageProperty` 与 `MemoryPoolPreference`，按 `ARCHITECTURE1` 换算的期望比对：UMA 且缓存一致时为写回与 L0，UMA 不缓存一致时为写合并与 L0，非 UMA 时为写合并与 L1。`GPUUploadHeapSupported` 为假时建一个 64 KiB 的 `GPU_UPLOAD` 提交缓冲、期望无法创建，行末写 `skipped=not_supported`；为真时建同一个缓冲（初始 `COMMON`；适配器最高只到核心级时不带 `ALLOW_UNORDERED_ACCESS`，另建一个带该标志的同类缓冲只打印 `hr`，其余适配器带该标志），经映射写入种子 0xC3 的图样，用复制队列拷进回读缓冲，映射读回比对 `0x37929dc5`；再建一个 64 KiB 的上传缓冲写种子 0x5A、拷进 GPU 上传缓冲、映射读回比对 `0x83d09dc5`。另建一个 `GPU_UPLOAD`、带共享标志的 64 KiB 堆，只打印返回值（规范写明这类堆不收共享标志）。判定用的缓冲仍无法创建、而本设备是核心级设备时（运行时在调用驱动之前拒绝 `D3D12_HEAP_TYPE_GPU_UPLOAD`；同一设备上自定义 L0 堆与已有内存堆都能建成，开发板实测），打 `SKIP` 并写 `reason=core_feature_level_no_custom_heap`，不判；是否核心级按本设备建 3D 队列的返回值判，每台设备探测一次。
    - `mem_write_watch`：默认堆带 `ALLOW_ONLY_BUFFERS | ALLOW_WRITE_WATCH`（0x2c0）建一次，期望被拒绝。再对上传、回读、自定义 L0 写合并、自定义 L0 写回四种堆各建一个同样标志的 64 KiB 堆，`GPUUploadHeapSupported` 为真时加一种 GPU 上传堆；偏移 0 放一个 64 KiB 缓冲，映射得指针后先 `ResetWriteWatch`，在第 0、5、15 页各写一个字节，`GetWriteWatch` 期望返回 0、3 页、页大小 4096、偏移 `0x0`、`0x5000`、`0xf000`，复位后再查期望 0 页；再做一次数据拷贝核对（种子 0x5A，期望 `0x83d09dc5`；回读堆一种改为从上传缓冲拷进它、映射读回）。无法创建堆的种类只打印建堆的返回值、不判定：运行时凭什么拒绝写监视堆还没有文档，结果由开发板上读出。`GetWriteWatch` 返回非 0 时写出 `GetLastError()`，页的结果只记录、不计失败：这说明 `Map` 交回的地址不在写监视的区域里。
    - `mem_manual_track`：`ManualWriteTrackingResourceSupported` 为假时建一个 64 KiB 的上传堆，标志为 `ALLOW_ONLY_BUFFERS | TOOLS_USE_MANUAL_WRITE_TRACKING`（0x20c0），期望被拒绝；为真或查询失败时只打印返回值。
    - `mem_existing_wb`：从一段 128 KiB 的 `VirtualAlloc` 写回缓存（`PAGE_READWRITE`）内存经 `OpenExistingHeapFromAddress` 打开堆。打开之前应用经自己的地址把前 64 KiB 写成种子 0x11、后 64 KiB 写成种子 0x12。打印 `GetDesc` 的 `Type`、`CPUPageProperty`、`MemoryPoolPreference`、`Flags` 与 `SizeInBytes`，与 WARP 实测的取值比对：写回缓存与文件映射的 `CPUPageProperty` 是 3（`WRITE_BACK`）、写合并是 2（`WRITE_COMBINE`），其余是 `Type=4`（`CUSTOM`）、`MemoryPoolPreference=1`（`L0`）、`Flags=0x421`（`SHARED | SHARED_CROSS_ADAPTER | ALLOW_SHADER_ATOMICS`）、`SizeInBytes` 等于整段区域。在偏移 0 与 64 KiB 各放一个带 `ALLOW_CROSS_ADAPTER` 的 64 KiB 放置缓冲，另在偏移 0 试一个不带该标志的放置缓冲、只打印建出的返回值并立即释放。两个放置缓冲各拷进回读缓冲的一段，映射读回的两段 FNV-1a 须是 `0x22389dc5` 与 `0x0b789dc5`；两块上传缓冲各写种子 0x5A、0x5B（FNV-1a `0x83d09dc5`、`0x41f29dc5`），各拷进一个放置缓冲，完成后经应用自己的地址读到的两段须是这两个值。再映射偏移 0 的放置缓冲，比对 `0x83d09dc5` 并打印映射指针是否等于应用的地址（`map_same`）；`Map` 失败只打印返回值。释放两个放置缓冲、堆与应用的内存，堆释放之后经应用的地址读一个字节，只需不崩溃。
    - `mem_existing_wc`：同上，内存的保护属性加 `PAGE_WRITECOMBINE`。运行时拒绝打开这种内存时只打印返回值并打 `SKIP`，不判定：运行时对写合并内存的规则没有文档，结果由开发板上读出。
    - `mem_existing_map`：同上，内存来自 `CreateFileMappingW(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, 131072, NULL)` 加 `MapViewOfFile`，堆经 `OpenExistingHeapFromFileMapping` 打开，后面各步的"应用的地址"指这份视图。
   - 核心级设备上，以上新增子测试的处理：`mem_heap_caps`、`mem_manual_track` 与已有内存三项仍然判定；`mem_gpu_upload` 在适配器最高只到核心级时判定用的缓冲不带 `ALLOW_UNORDERED_ACCESS`，它仍无法创建时打 `SKIP reason=core_feature_level_no_custom_heap`，不判：运行时在调用驱动之前拒绝；`mem_write_watch` 五种 CPU 可见的堆中无法创建的堆种类只打印（`judged=0`）；默认堆仍按期望被拒绝并判为通过。这些子测试的拷贝都在复制队列上执行：核心级设备只收计算与复制队列，3D 队列在 `CreateCommandQueue` 处被运行时拒绝 [参考: ext-src\ms-win32-direct3d12\desktop-src\direct3d12\core-feature-levels.md:69-71]。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 建不成设备时不做子测试：二十个子测试各打一行 `TEST <测试名> SKIP a<序号> hr=<建设备的返回值>`，不计入 `pass` 与 `fail`。

## `-pso` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器。目标与 `-device` 相同：硬件适配器；给 `-warp` 时只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器按 `1_0_CORE` 建一次设备，打印 `D12P-CREATE` 行（含耗时）。
4. 建成设备时依次运行九个子测试。着色器字节是 `dxc` 写出的 DXBC 容器全文。`CreateComputePipelineState` 直接接收这份容器。下面每条写出该子测试创建的根签名与着色器。入口名都是 `main`。`pso_tables`、`pso_counter`、`pso_limits`、`pso_wave`、`pso_int64` 的根签名都是 1.1 版：每个描述符范围单独占一个根参数，参数类型是描述符表；可见性为 `D3D12_SHADER_VISIBILITY_ALL`；范围标志与根签名标志为 `NONE`；静态采样器为 0 个。寄存器号都是 0。
   - `pso_empty`：根签名为 1.2 版、0 个参数、0 个静态采样器、`Flags` 为 0。着色器是 `cs_empty`。该着色器是空函数，工作组 1×1×1，没有资源，与运行时建设备时的内部计算着色器相同。管线状态创建成功为通过。
   - `pso_rsig`：1.0、1.1、1.2 各建一个根签名。每个含四类根参数：描述符表（`t0` 一个 SRV）、根常量（`b0` 一个双字）、根 CBV（`b1`）、根 UAV（`u0`）。四类寄存器互不重叠。可见性为 `D3D12_SHADER_VISIBILITY_ALL`。1.1 与 1.2 的范围标志和根描述符标志为 `NONE`。恰好 64 个双字的根签名须创建成功：根常量 62 个双字，再加一个根 CBV。65 个双字在此基础上再加一张描述符表。序列化拒绝或 `CreateRootSignature` 拒绝都记 `PASS`，并打印 `hr`。两步都成功则记 `FAIL`。
   - `pso_root`：三份计算管线状态。`cs_root_uav_raw` 配根 UAV `u0`。`cs_root_cbv` 配根 CBV `b0` 与根 UAV `u0`。`cs_root_constants` 配 `b0` 上 4 个双字的根常量，以及根 UAV `u0`。后两份着色器把加载结果写入 `u0`。当加载结果没有写入目标时，`dxc` 不保留常量缓冲。因此根签名同时覆盖 `u0`。三份都创建成功为通过。
   - `pso_loop`：根签名和着色器与 `pso_empty` 相同。建拆计算管线状态 200 次。循环前后各取一次进程私有字节数并打印。次数与私有字节数都不判定，不输出 `TEST` 行。
   - `pso_tables`：五份计算管线状态。前四份都须创建成功；第五份 `cs_table_unbounded` 的期望按设备的资源绑定层级选，见本条末尾。`cs_table_structured` 用两张表：空间 0 的 `t0` 是一个结构化 SRV，空间 0 的 `u0` 是一个原始 UAV，着色器把 SRV 的加载结果写入这个 UAV。`cs_table_raw` 用一张表：空间 0 的 `u0`，一个原始 UAV。`cs_table_typed` 的根签名与 `cs_table_raw` 相同，范围类型是 UAV；着色器是 `RWBuffer<uint>`，这个 UAV 是类型化的。`cs_root_cbv` 用两张表：空间 0 的 `b0` 是一个 CBV，空间 0 的 `u0` 是一个原始 UAV。同一份着色器在 `pso_root` 里按根 CBV 配对，在本项里按描述符表中的 CBV 配对。程序里的寄存器不变。根描述符与描述符表的差别在根签名。`cs_table_unbounded` 用两张表：空间 1 的 `t0` 是无界结构化 SRV，个数为 `0xFFFFFFFF`，下标动态；空间 0 的 `u0` 是一个原始 UAV。无界范围独占一张表。1.1 版才接受这个个数。`cs_table_unbounded` 的期望：`-pso` 在每台设备上查一次 `D3D12_FEATURE_D3D12_OPTIONS` 的 `ResourceBindingTier`。层级 2 以上时，根签名与管线状态都须创建成功。层级 1 时，`CreateRootSignature` 须返回 `E_INVALIDARG`（`0x80070057`）；序列化失败、返回别的值，或根签名创建成功，都记失败（根签名创建成功时仍创建一次管线状态并打印 `stage=pso` 一行）。查询失败时按层级 1 处理。原因：无界范围要求资源绑定层级 2 以上 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/example-root-signatures]，层级 1 的每个着色器阶段在全部描述符表里至多 128 个 SRV [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/hardware-support]。开发板实测（驱动包 30.0.1111.1949）：本项目的适配器报资源绑定层级 1，这份根签名的 `CreateRootSignature` 返回 `0x80070057`，驱动日志里没有这份根签名的创建行；之后的驱动包在核心级与 11_0 报层级 2、在 11_1 报层级 3，根签名与管线状态都创建成功。电脑上的 WARP 报层级 3，同样创建成功。运行时在调用驱动之前拒绝 [推断]。
   - `pso_counter`：着色器是 `cs_counter`（`RWStructuredBuffer` 的 `IncrementCounter`）。根签名是一张表，空间 0 的 `u0`，一个 UAV。计数器附在这个 UAV 上，根签名不另设范围。管线状态创建成功为通过。
   - `pso_limits`：着色器是 `cs_limits`。工作组 1024×1×1，`groupshared` 为 8192 个 `uint`，共 32768 字节。根签名与 `cs_table_raw` 相同：一张表，空间 0 的 `u0`，一个原始 UAV。管线状态创建成功为通过。
   - `pso_wave`：着色器是 `cs_wave`。工作组 8×8×1，使用 `WaveActiveSum`、`WavePrefixSum`、`WaveReadLaneAt`、`QuadReadAcrossX`。根签名与 `cs_table_raw` 相同。管线状态创建成功为通过。
   - `pso_int64`：着色器是 `cs_int64`（`uint64_t` 的加、乘与移位）。创建管线状态之前调用 `CheckFeatureSupport` 的 `D3D12_FEATURE_D3D12_OPTIONS1`。查询失败时记失败，原因写 `stage=options1` 与查询的 `hr`：能力没有查到，不能当作设备不支持 64 位整数。查询成功且 `Int64ShaderOps` 为 0 时，打 `SKIP`，明细行与 `TEST` 行都打印 `WaveOps` 与 `Int64ShaderOps` 的取值。`Int64ShaderOps` 为 1 时，根签名与 `cs_table_raw` 相同，管线状态创建成功为通过。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 设备无法创建时不做子测试。九个子测试各打一行 `TEST <测试名> SKIP a<序号> hr=<建设备的返回值>`，不计入 `pass` 与 `fail`。
- 明细行前缀是 `D12P-PSO`，`test=` 为子测试名。`pso_empty`、`pso_root` 以及 `pso_tables`、`pso_counter`、`pso_limits`、`pso_wave`、`pso_int64` 在创建管线状态时带 `shader=`、`stage=pso` 与 `hr=`。根签名版本行在成功时带 `hr=`；失败时另有 `stage=`。`stage` 取 `container`、`serialize`、`create`、`pso` 或 `options1`。`pso_loop` 的字段是 `n`、`ok` 与 `private_bytes=<前>-><后>`。根签名未能创建时另有 `stage=` 与 `hr=`。某一次管线状态未能创建时另有 `first_fail=<序号>:0x<8 位>`。`pso_int64` 先打一行 `stage=options1`，字段为 `hr=`、`wave_ops=` 与 `int64=`。`pso_tables` 的 `shader=cs_table_unbounded` 一行在行末另有 `binding_tier=<层级> expect=<create|reject>`：`binding_tier` 是选期望用的层级，`expect=create` 表示须创建成功，`expect=reject` 表示 `CreateRootSignature` 须返回 `E_INVALIDARG`；层级查询失败时再有 `tier_hr=0x<8 位>`。
- `pso_int64` 的能力查询成功且 `Int64ShaderOps` 为 0 时，设备已经建成。`TEST` 行为 `SKIP a<序号> wave_ops=<0|1> int64=<0|1>`，不计入 `pass` 与 `fail`。跳过的原因是 `OPTIONS1` 的 `WaveOps` 与 `Int64ShaderOps`。
- 单 GPU 上，`CreateRootSignature` 与计算管线状态的 node mask 为 0。运行时再写成驱动看到的节点位。
- 本子命令不开窗口，不在屏幕上绘制。根签名与管线状态建完即拆。

## `-queue` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器，目标与 `-device` 相同：硬件适配器；给 `-warp` 时只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器按 `1_0_CORE` 建一次设备，打印 `D12P-CREATE` 行（含耗时）。
4. 建出设备时依次运行七个子测试，各打印明细行与一行 `TEST`：
   - `que_create`：建计算队列与复制队列各一个，读回 `GetDesc` 并核对类型；直接队列也建一次，只打印返回值，不判定。
   - `que_fence_cpu`：在计算队列上 `Signal` 栅栏到 1，`SetEventOnCompletion` 后 `WaitForSingleObject` 等 5 s；再在 CPU 上 `Signal` 到 2，核对 `GetCompletedValue` 等于 2。
   - `que_order`：两个队列之间经两条栅栏排序。B 队列先 `Wait(F1,1)` 再 `Signal(F2,1)`；100 ms 后 F2 仍为 0；A 队列 `Signal(F1,1)` 后 F2 在 5 s 内到 1。计算到复制、复制到计算两个方向各做一次，再做一次由 CPU `Signal(F1)` 解除。
   - `que_ts`：计算队列取一次 `GetTimestampFrequency`，判频率大于 0；复制队列取不到时打一行 `SKIP` 与 `hr`，不判：复制队列的时间戳能力由 1069 报 `FALSE`；取到时也取两次校准并打印，不判。计算队列隔 100 ms 取两次 `GetClockCalibration`，把 GPU 计数差按频率折算成时长、把 CPU 计数差按 `QueryPerformanceFrequency` 折算成时长，两者相差不超过 1% 才通过。
   - `que_prio`：建一个 `Priority` 为 `D3D12_COMMAND_QUEUE_PRIORITY_HIGH` 的计算队列，建出即通过；再建一个 `Priority` 为 `D3D12_COMMAND_QUEUE_PRIORITY_GLOBAL_REALTIME` 的计算队列，只打印返回值，不判定。
   - `que_resident`：建一个栅栏，对它调 `MakeResident` 与 `Evict`，两个调用都回 `S_OK` 才通过。
   - `que_loop`：建拆计算队列 200 次，前后各取一次进程的句柄数与私有字节数。判每次都建出；句柄数与私有字节数的差值只打印，不判增长。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 建不成设备时不做子测试：七个子测试各打一行 `TEST <测试名> SKIP a<序号> hr=<建设备的返回值>`，不计入 `pass` 与 `fail`。
- 明细行的前缀是 `D12P-QUE`，七种行格式如下：
  - `que_create`：`a<序号> test=que_create type=<compute|copy|direct> hr=0x<8 位>`；计算与复制队列另有 `desc_type=<类型或 -> priority=<值> flags=0x<值> node_mask=<值>`，直接队列只打印到 `hr`。
  - `que_fence_cpu`：`a<序号> test=que_fence_cpu queue_hr=0x<8 位> fence_hr=0x<8 位> signal_hr=0x<8 位> set_event_hr=0x<8 位> wait=<等待结果> completed=<完成值> cpu_signal_hr=0x<8 位>`。
  - `que_order`：`a<序号> test=que_order dir=<compute_to_copy|copy_to_compute|cpu_release> f1_hr=0x<8 位> f2_hr=0x<8 位> wait_hr=0x<8 位> signal_hr=0x<8 位> f2_early=<值> release_hr=0x<8 位> wait=<等待结果> f2_late=<值>`。
  - `que_ts`：`a<序号> test=que_ts queue=<compute|copy> freq_hr=0x<8 位> freq=<Hz> calib_hr=0x<8 位>,0x<8 位> gpu_delta=<计数> cpu_delta=<计数> qpc_freq=<Hz> gpu_us=<微秒> cpu_us=<微秒> diff_permille=<千分比> skip=<0|1>`；复制队列无法创建时打 `a<序号> test=que_ts queue=copy create_hr=0x<8 位> skip=1`，取不到频率时另打一行 `TEST que_ts SKIP a<序号> queue=copy hr=0x<8 位>`。
  - `que_prio`：`a<序号> test=que_prio high_hr=0x<8 位> high_desc_prio=<GetDesc 读回的优先级> realtime_hr=0x<8 位>`。
  - `que_resident`：`a<序号> test=que_resident fence_hr=0x<8 位> make_hr=0x<8 位> evict_hr=0x<8 位>`。
  - `que_loop`：`a<序号> test=que_loop n=<次数> ok=<建出次数> failed=<失败次数> first_fail_hr=0x<8 位> handles=<前>-><后> private_bytes=<前>-><后>`。
- `wait=` 是 `WaitForSingleObject` 的返回值：`0` 表示等到，`258` 表示 5 s 超时。`desc_type`、`priority`、`flags`、`node_mask` 是计算与复制队列 `GetDesc` 读回的队列描述；运行时会按设备节点改写节点掩码，因此只核对类型。
- `diff_permille` 是两段时长的差值相对 CPU 时长的千分比，`10` 表示 1%。`gpu_delta`、`cpu_delta` 是两次 `GetClockCalibration` 的计数差；`qpc_freq` 是 `QueryPerformanceFrequency` 的返回值。
- `que_loop` 的 `handles` 与 `private_bytes` 取法与 `D12P-DEVLOOP` 相同（`GetProcessHandleCount` 与 `K32GetProcessMemoryInfo` 的 `PrivateUsage`）。`first_fail_hr` 是第一个失败的建队列调用的返回值，全部建出时为 0。

## `-bind` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器。目标与 `-device` 相同：硬件适配器；给 `-warp` 时只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器按 `1_0_CORE` 建一次设备，打印 `D12P-CREATE` 行（含耗时）。
4. 建成设备时依次运行六个子测试。描述符堆经 `CreateDescriptorHeap` 建立，`NodeMask` 为 0。CPU 侧堆的 `Flags` 为 `D3D12_DESCRIPTOR_HEAP_FLAG_NONE`。着色器可见堆的 `Flags` 为 `D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE`。堆与缓冲用完即释放。
   - `bind_heaps`：四类各建 CPU 侧堆 1 个与 4096 个。着色器可见的 CBV/SRV/UAV 堆建 1 个与 1,000,000 个。着色器可见的采样器堆建 1 个与 2048 个。这十二次的返回值须为 `S_OK`。视图堆 1,000,001 个、采样器堆 2049 个、着色器可见的 RTV 与 DSV（各 1 个）只打印 `hr`，不判定。适配器最高只到核心级时（`-bind` 在每台设备上查一次 `D3D12_FEATURE_FEATURE_LEVELS`，`MaxSupportedFeatureLevel` 为 `D3D_FEATURE_LEVEL_1_0_CORE`），采样器、RTV 与 DSV 三类堆仍然调用并打印 `hr`，都不判定，须为 `S_OK` 的只剩 CBV/SRV/UAV 堆的四次。判的是适配器的最高等级，不是建设备时请求的等级。原因：核心级不支持纹理采样器，只支持计算着色器，没有渲染目标等图形管线功能 [网页: https://learn.microsoft.com/en-us/windows/win32/direct3d12/core-feature-levels]。开发板实测：本项目的适配器最高只到核心级，CPU 侧与着色器可见的采样器堆、CPU 侧的 RTV 与 DSV 堆都返回 `0x80070057`，同一设备上 CPU 侧的 CBV/SRV/UAV 堆创建成功，驱动日志里没有这三类堆的创建行；电脑上的 WARP 最高等级在 `12_0` 以上，按 `1_0_CORE` 建的设备上这三类堆都创建成功。运行时按适配器的最高等级在调用驱动之前拒绝 [推断]。查询失败时十二次仍然判定。
   - `bind_handles`：四类各调用一次 `GetDescriptorHandleIncrementSize`，打印增量，并判大于 0。再建两块各 1 个描述符的着色器可见 CBV/SRV/UAV 堆，两块同时存在时读取起点。两块的 CPU 起点与 GPU 起点都须非 0。GPU 句柄区间是半开区间［起点，起点 + 个数 × 增量），两段不得相交。再建一块 1 个描述符的 CPU 侧 CBV/SRV/UAV 堆，CPU 起点须非 0。该堆的 GPU 起点只打印。在 Windows 上，C 接口用输出参数 `RetVal` 取这两种起点。
   - `bind_loop`：建拆 1,000,000 个描述符的着色器可见 CBV/SRV/UAV 堆 20 次，再建拆 4096 个描述符的 CPU 侧 CBV/SRV/UAV 堆 200 次。每段循环前后各取一次进程句柄数与私有字节数。次数、返回值与两个差值都只打印，不输出 `TEST` 行。
   - `bind_views`：建两块 65536 字节的提交缓冲，再在 16 个描述符的 CPU 侧 CBV/SRV/UAV 堆上写 11 个视图。上传堆缓冲的初始状态是 `GENERIC_READ`，资源标志为 `NONE`。默认堆缓冲的初始状态是 `COMMON`，资源标志为 `ALLOW_UNORDERED_ACCESS`。两个缓冲的 GPU 地址都须非 0。槽位与视图如下。写完后 `GetDeviceRemovedReason` 为 `S_OK` 才通过。三个创建视图的入口没有返回值，因此用设备是否移除作为这 11 次写入的结果。
     - 槽位 0：CBV。地址是上传堆缓冲的 GPU 地址，`SizeInBytes` 为 256。
     - 槽位 1：原始 SRV。资源是默认堆缓冲，格式 `R32_TYPELESS`，`RAW`，元素从 0 起共 64 个（256 字节）。
     - 槽位 2：原始 UAV。资源与范围同槽位 1，无计数器。
     - 槽位 3：结构化 SRV。资源是默认堆缓冲，格式 `UNKNOWN`，步长 16，元素从 0 起共 16 个（256 字节）。
     - 槽位 4：结构化 UAV。资源与范围同槽位 3，无计数器。
     - 槽位 5：类型化 SRV。资源是默认堆缓冲，格式 `R32G32B32A32_FLOAT`，元素从 0 起共 16 个（256 字节），分量映射为缺省值。
     - 槽位 6：类型化 UAV。资源是默认堆缓冲，格式 `R32_UINT`，元素从 0 起共 64 个（256 字节），无计数器。
     - 槽位 7：带计数器的结构化 UAV。数据范围同槽位 3。计数器是同一块默认堆缓冲，`CounterOffsetInBytes` 为 4096。数据占字节 0～255，计数器占字节 4096～4099，两段不相交。
     - 槽位 8：空 SRV。资源为空。描述是缓冲维度的类型化视图，格式 `R32_FLOAT`，元素 1 个，分量映射为缺省值。当资源与描述同时为空时，运行时把这次调用判为无效并移除设备。因此描述按类型化缓冲填写，资源指针为空。
     - 槽位 9：空 UAV。资源与计数器资源都为空。描述是缓冲维度的类型化视图，格式 `R32_UINT`，元素 1 个，无计数器。当资源、计数器与描述同时为空时，运行时同样移除设备。因此描述按类型化缓冲填写，两个资源指针为空。
     - 槽位 10：地址为 0 的 CBV。`BufferLocation` 为 0，`SizeInBytes` 为 0。地址 0 没有对应的分配，大小取 0，这个视图是空的。
     - 适配器最高只到核心级时，运行时拒绝类型化缓冲视图并移除设备，资源为空时也拒绝（见"核心级设备上运行时多出的校验"）。槽位 5、6 因此不建，槽位行仍然打印，行末加 `judged=0 reason=core_level`；槽位 8、9 的描述改按结构化缓冲填写（格式 `UNKNOWN`，步长 4，元素 1 个），仍然建，槽位行的 `format=UNKNOWN stride=4`。其余七个槽位不变。
     - 槽位 11～15 不写。缓冲或堆建不成，或 CBV/SRV/UAV 的增量为 0 时，不写视图，本项失败。
   - `bind_copy`：建三块各 16 个描述符的 CBV/SRV/UAV 堆。CPU 侧源堆的标志为 `NONE`，着色器可见目的堆的标志为 `SHADER_VISIBLE`，CPU 侧目的堆的标志为 `NONE`。然后调用三次拷贝，类型都是 CBV/SRV/UAV。`CopyDescriptorsSimple` 把 16 个描述符从源堆起点拷到着色器可见堆起点。`CopyDescriptors` 的目的区间大小为 3 与 2，起点是着色器可见堆的描述符 0 与 3；源区间大小为 1 与 4，起点是源堆的描述符 0 与 1；两侧总数都是 5。再一次 `CopyDescriptorsSimple` 把 16 个描述符从源堆起点拷到 CPU 侧目的堆起点。`copies` 打印调用次数，这三次都执行时为 3。之后 `GetDeviceRemovedReason` 为 `S_OK` 才通过。任一块堆建不成或增量为 0 时不调用拷贝，本项失败。
   - `bind_resident`：建三块各 1 个描述符的堆：着色器可见的 CBV/SRV/UAV 堆、着色器可见的采样器堆、CPU 侧的 CBV/SRV/UAV 堆。每块先 `MakeResident` 再 `Evict`。堆刚建出时已经驻留，再次驻留与随后的逐出都须返回 `S_OK`。六次调用都返回 `S_OK` 才通过。堆建不成时不调用驻留与逐出，明细里这两个返回值为 `E_FAIL`。适配器最高只到核心级时，采样器堆一块仍然调用并打印，不判定，其余两块的四次调用都返回 `S_OK` 才通过；原因与 `bind_heaps` 相同。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 建不成设备时不做子测试。六个子测试各打一行 `TEST <测试名> SKIP a<序号> hr=<建设备的返回值>`，不计入 `pass` 与 `fail`。
- 明细行的前缀是 `D12P-BIND`。行格式如下：
  - `bind_heaps`：`a<序号> test=bind_heaps type=<cbv_srv_uav|sampler|rtv|dsv> vis=<cpu|shader> count=<个数> hr=0x<8 位> judged=<0|1> [reason=<core_level|print_only>]`。`judged=1` 表示这一行的 `hr` 须为 `S_OK`，`judged=0` 表示只打印。`reason=core_level` 是适配器最高只到核心级时的采样器、RTV 与 DSV 堆；`reason=print_only` 是超出上限的两次与着色器可见的 RTV、DSV。
  - `bind_handles` 的增量行：`a<序号> test=bind_handles type=<类型> increment=<字节>`。
  - `bind_handles` 的堆行：`a<序号> test=bind_handles heap=<shader0|shader1|cpu> vis=<cpu|shader> type=cbv_srv_uav count=<个数> hr=0x<8 位> cpu=0x<起点> gpu=0x<起点>`。
  - `bind_loop`：`a<序号> test=bind_loop kind=<shader_view|cpu> n=<次数> count=<个数> ok=<建出次数> first_fail_hr=0x<8 位> handles=<前>-><后> private_bytes=<前>-><后>`。全部建出时 `first_fail_hr` 为 0。
  - `bind_views` 的缓冲行：`a<序号> test=bind_views resource=<upload|default> bytes=<字节> hr=0x<8 位> gpu=0x<地址>`。
  - `bind_views` 的堆行：`a<序号> test=bind_views heap=cpu vis=cpu type=cbv_srv_uav count=16 hr=0x<8 位>`。
  - `bind_views` 的槽位行：`a<序号> test=bind_views slot=<0～10> kind=<cbv|srv_raw|uav_raw|srv_struct|uav_struct|srv_typed|uav_typed|uav_counter|srv_null|uav_null|cbv_zero> resource=<upload|default|none> format=<格式或 -> elements=<个数> stride=<字节> raw=<0|1> counter=<-|偏移> addr=0x<地址> bytes=<字节> removed=0x<8 位> [judged=0 reason=core_level]`。行末的 `judged=0 reason=core_level` 只出现在适配器最高只到核心级时没有建的槽位 5、6 上。没有计数器时 `counter` 为 `-`。`removed` 是建完这个视图时 `GetDeviceRemovedReason` 的返回值：运行时拒绝视图时移除设备，第一条 `removed` 不为 0 的槽位行就是被拒的视图，之后各行的取值相同。
  - `bind_views` 的结果行：`a<序号> test=bind_views removed=0x<8 位>`。这是写完视图之后 `GetDeviceRemovedReason` 的返回值。
  - `bind_copy` 的堆行：`a<序号> test=bind_copy heap=<src_cpu|dst_shader|dst_cpu> vis=<cpu|shader> type=cbv_srv_uav count=16 hr=0x<8 位>`。
  - `bind_copy` 的 Simple 行：`a<序号> test=bind_copy op=<simple_cpu_to_shader|simple_cpu_to_cpu> descriptors=16`。
  - `bind_copy` 的区间行：`a<序号> test=bind_copy op=ranges_cpu_to_shader descriptors=5 dest_sizes=3,2 src_sizes=1,4 dest_slots=0,3 src_slots=0,1`。
  - `bind_copy` 的结果行：`a<序号> test=bind_copy copies=<次数> removed=0x<8 位>`。`copies` 是拷贝入口的调用次数。三次都执行时为 3。
  - `bind_resident`：`a<序号> test=bind_resident vis=<cpu|shader> type=<cbv_srv_uav|sampler> count=1 create_hr=0x<8 位> make_hr=0x<8 位> evict_hr=0x<8 位> judged=<0|1> [reason=core_level]`。堆建不成时 `make_hr` 与 `evict_hr` 为 `E_FAIL`（`0x80004005`），表示没有调用。`judged=0 reason=core_level` 只出现在适配器最高只到核心级时的采样器堆一行。
- `handles` 与 `private_bytes` 的取法与 `D12P-DEVLOOP` 相同。`first_fail_hr` 是该段里第一个失败的 `CreateDescriptorHeap` 的返回值。
- 本子命令不开窗口，不在屏幕上绘制。描述符堆与缓冲用完即释放。
## `-cmd` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器，目标与 `-device` 相同：硬件适配器；给 `-warp` 时只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器按 `1_0_CORE` 建一次设备，打印 `D12P-CREATE` 行（含耗时）。
4. 建出设备时依次运行八个子测试，各打印明细行与一行 `TEST`。核心级没有直接队列，命令都在计算或复制队列上执行，列表相应用 COMPUTE 与 COPY 两类：
   - `cmd_alloc`：计算与复制两类各建一个命令分配器与一张命令列表，逐项判建列表、`Close`、`Reset` 与再次 `Close` 的返回值；第一张列表复位、关闭、执行之后立即复位（不等 GPU 完成，D3D12 允许），栅栏等待确认这次执行完成；拆掉第一张列表后，同一分配器再给第二张（一张列表还挂在分配器上时，运行时不再把分配器给第二张），第二张关闭、复位、再关闭；建拆命令列表 1000 次。
   - `cmd_copy`：上传堆 1 MiB 递增图案（偏移 4*j 处的双字取 j）经 `CopyBufferRegion` 到默认堆、再到回读堆，计算队列执行、栅栏等待后逐字节比对；再用源偏移 3、目的偏移 1、长度 5 拷一次，比对回读堆前 5 字节；`CopyResource` 默认堆到回读堆整段一次，比对第 2 轮之后的内容；复制队列用 COPY 类列表把 1 MiB 的链再拷一次。
   - `cmd_wbi`：建一个 COMPUTE 类分配器、一个计算队列、默认堆与回读堆各一个 64 字节缓冲，再直接按 `ID3D12GraphicsCommandList2` 建列表（`WriteBufferImmediate` 只在该接口上）。分配器、队列与两个缓冲都建出、`CreateCommandList` 返回 `E_NOINTERFACE`（`0x80004002`）时打一行 `SKIP`，不判：这台运行时没有这个接口。前面任一步失败，或建列表返回别的失败值，记失败，原因写按建的次序第一处失败的那一步与 `hr`（`alloc_hr`、`queue_hr`、`buf_hr` 或 `list2_hr`）；分配器没有建出时 `CreateCommandList` 收到空分配器也返回失败，那是分配器的失败。都建出时在一张列表上写 16 个 `WriteBufferImmediate`，DEFAULT、MARKER_IN、MARKER_OUT 三种模式按序号轮转出现（运行时对驱动不支持的 MARKER 模式按 DEFAULT 落盘，判定只看写进的值），同列表拷到回读堆，执行后读回逐个双字比对。明细行打印 `D3D12_FEATURE_D3D12_OPTIONS3` 的 `WriteBufferImmediateSupportFlags` 作对照，不判定。
   - `cmd_barrier`：建的对象是一个计算队列、一个 COMPUTE 类分配器与列表、上传/默认/回读三个 1 MiB 缓冲（上传堆写同一份递增图案）。三轮共用这张列表，每轮关闭后执行、栅栏等待、读回比对。第 1 轮录整段拷贝、默认堆的转换屏障 `COPY_DEST`→`COPY_SOURCE`、再整段拷出，比对全图案；第 2 轮先把默认堆整条转回 `COPY_DEST`，写偏移 64 起的 64 字节，录拆分屏障一对（`BEGIN_ONLY` 与 `END_ONLY` 的 `COPY_DEST`→`COPY_SOURCE`，两条之间插一条与默认堆无关的 32 字节拷贝），`END_ONLY` 之后把这 64 字节拷出，比对含这两段的整段；第 3 轮录一次资源为空的 UAV 屏障（`pResource` 为 NULL，作用于全部 UAV 访问），默认堆仍是 `COPY_SOURCE`、偏移 64～127 仍是第 2 轮写进的内容，整段拷出比对（该区间按第 2 轮写入的内容比对）。
   - `cmd_ts`：先打一行 `stage=feature`（`D3D12_FEATURE_D3D12_OPTIONS3` 的 `CopyQueueTimestampQueriesSupported`）。计算队列一轮建的对象是 COMPUTE 类分配器与列表、一个计算队列、`TIMESTAMP` 查询堆（2 个查询）、上传与默认各一个 16 MiB 缓冲、回读堆 32 字节缓冲；列表录时间戳 0、整段拷贝、时间戳 1，执行后复位列表再录 `ResolveQueryData`（两个、64 位、目的偏移 0），执行后映射读回 `t0` 与 `t1`，判 `t1 ≥ t0` 且按 `GetTimestampFrequency` 折算的时长在 0～1 s。`CopyQueueTimestampQueriesSupported` 为真时在复制队列再做一轮：另建 COPY 类分配器与列表、一个复制队列、`COPY_QUEUE_TIMESTAMP` 查询堆（2 个查询）与一个 32 字节回读缓冲，上传与默认缓冲复用；为假时打一行 `TEST cmd_ts SKIP a<序号> queue=copy copy_ts=0`，不计入判定；`OPTIONS3` 查询失败时记失败，原因写 `queue=copy opt3_hr=0x<8 位>`。适配器最高只到核心级或普通级时运行时的 `CreateQueryHeap` 不收 `COPY_QUEUE_TIMESTAMP` 堆（见"核心级设备上运行时多出的校验"），本项目的驱动在这两个等级上把 `CopyQueueTimestampQueriesSupported` 报假：开发板上这一行是 `copy_ts=0`，复制队列一轮打 `SKIP`，`cmd_ts` 的结论只由计算队列一轮决定。
   - `cmd_ts_unwritten`：建的对象是一个计算队列、一个 COMPUTE 类分配器与列表、8 个查询的 `TIMESTAMP` 查询堆与一个 64 字节回读缓冲（经映射预先填满 0xCD）。列表只录 `EndQuery` 下标 0，再录 `ResolveQueryData`（下标 0～7、64 位、目的偏移 0），执行加等待后映射读回。D3D12 对从未写过的下标的结果不作规定；本项目的驱动在查询堆第一次被提交时整池初始化（模块文档 [时间戳查询](../../commands/timestamp-queries/design.md)），从未写过的下标读回初始化时写下的时间戳。
   - `cmd_reuse`：建的对象是一个计算队列、一个 COMPUTE 类分配器与列表、上传与回读各一个 64 KiB 缓冲。第 1 轮录整段拷贝、关闭、执行加等待、比对全图案；第 2 轮同一张已关闭的列表再执行一次（不复位，D3D12 允许重复执行），再比对；第 3 轮栅栏到达后先复位分配器、再复位列表，录一条目的偏移 16、长度 4096 的拷贝，执行加等待后比对整段。
   - `cmd_loop`：建拆分配器与命令列表 200 次（每轮建一个 COMPUTE 类分配器与一张列表，关闭后拆），打印前后的句柄数与私有字节数；判定只看每次都建出并关闭，两个差值只打印，不判增长。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 建不成设备时不做子测试：八个子测试各打一行 `TEST <测试名> SKIP a<序号> hr=<建设备的返回值>`，不计入 `pass` 与 `fail`。
- 明细行的前缀是 `D12P-CMD`。`cmd_alloc` 的行：两类各一行 `a<序号> test=cmd_alloc type=<compute|copy> alloc_hr=0x<8 位> create_hr=0x<8 位> close_hr=0x<8 位> reset_hr=0x<8 位> close2_hr=0x<8 位>`，另有 `stage=exec_reset`（`reset_hr`、`close_hr`、`fence_hr`、`wait`、`reset2_hr`）与 `stage=two_lists`（`create_hr`、`close_hr`、`reset_hr`、`close2_hr`）两行，以及建拆循环一行 `n=<次数> ok=<建出次数> failed=<失败次数> first_fail_hr=0x<8 位>`。
- `cmd_copy` 的行：`stage=setup` 一行（两个分配器、两个队列、两张列表、三个缓冲与写入图样的返回值），四轮各一行 `queue=<compute|copy> stage=<chain|off13|res> reset_hr=0x<8 位> close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> diff=<不一致字节数>`；第 1 与第 4 轮的列表建出即在录制状态，行里没有 `reset_hr`；`off13` 一行的比对长度是 5 字节，`res` 一行的期望是第 2 轮之后的默认堆内容。
- `cmd_wbi` 的行：先是 `a<序号> test=cmd_wbi stage=setup alloc_hr=0x<8 位> queue_hr=0x<8 位> buf_hr=0x<8 位> list2_hr=0x<8 位>` 一行（分配器、队列、两个缓冲与列表的返回值）；这几步都成功时再有一行 `a<序号> test=cmd_wbi wbi_flags=<支持的模式或 -> list2_hr=0x<8 位> close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> diff=<不一致字节数>`。
- `cmd_barrier` 的行：`stage=setup` 一行（分配器、队列、列表、三个缓冲与写入图样的返回值），三轮各一行 `stage=<chain|split|uav> reset_hr=0x<8 位> close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> diff=<不一致字节数>`；第 1 轮的列表建出即在录制状态，行里没有 `reset_hr`。
- `cmd_ts` 的行：每个队列一轮，先是该轮的 `stage=setup` 一行（`queue=<compute|copy>`、分配器、队列、列表、查询堆、`qheap_type=<1|5>` 与回读缓冲的返回值），然后 `stage=copy` 一行（`close_hr`、`fence_hr`、`wait`）与 `stage=resolve` 一行（`reset_hr`、`close_hr`、`fence_hr`、`wait`、`read_hr`、`t0=<计数>`、`t1=<计数>`、`freq=<Hz>`、`delta_us=<微秒>`）。`CopyQueueTimestampQueriesSupported` 为假时另打一行 `TEST cmd_ts SKIP a<序号> queue=copy copy_ts=0`，不计入 `pass` 与 `fail`。
- `cmd_ts_unwritten` 的行：`stage=setup` 一行（分配器、队列、列表、查询堆、`count=8`、回读缓冲与预填映射的返回值），`stage=resolve` 一行（`close_hr`、`fence_hr`、`wait`、`read_hr`、`removed=0x<设备移除原因>`、`t0`、`t1`、`t7` 与 `unwritten_cd=<下标 1～7 里仍是填充值的个数>`）。
- `cmd_reuse` 的行：`stage=setup` 一行，`stage=exec1`、`stage=exec2` 与 `stage=realloc` 各一行（`close_hr`、`fence_hr`、`wait`、`read_hr`、`diff`；`exec2` 不复位列表，行里没有 `close_hr`；`realloc` 行另有 `alloc_reset_hr` 与 `reset_hr`）。
- `cmd_loop` 的行：`a<序号> test=cmd_loop n=<次数> ok=<建出次数> failed=<失败次数> first_fail_hr=0x<8 位> handles=<前>-><后> private_bytes=<前>-><后>`，句柄数与私有字节数的取法与 `que_loop` 相同。
- `wait=` 是 `WaitForSingleObject` 的返回值：`0` 表示等到，`258` 表示 5 s 超时。`diff` 是读回与期望不一致的字节数，映射读不进时为比对长度。`ExecuteCommandLists` 返回 `void`，明细行不打印它的返回值，执行失败由栅栏等待超时暴露。

## `-compute` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器，目标与 `-device` 相同：硬件适配器；给 `-warp` 时只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器按 `1_0_CORE` 建一次设备，打印 `D12P-CREATE` 行（含耗时）。
4. 建出设备时依次运行八个子测试，各打印明细行与一行 `TEST`。着色器取自 `d3d12probe_pso_dxil.h` 里的容器，另有一份只给本组用的 `cs_table_struct_id`（`d3d12probe_compute_dxil.h`）。"按元素下标写 `id+1`"的 UAV 有两种写法，按每台设备查到的最高等级选：类型化（`R32_UINT` 的视图配 `cs_table_typed`，着色器里是 `RWBuffer<uint>`）与结构化（格式 `UNKNOWN`、步长 4 的视图配 `cs_table_struct_id`，着色器里是 `RWStructuredBuffer<uint>`）。两份着色器写出的内容相同，读回的判法不变。适配器最高只到核心级时用结构化的写法：运行时在那里拒绝类型化缓冲视图并移除设备（见"核心级设备上运行时多出的校验"）。下面各条写的是类型化的写法，`compute_table`、`compute_queues`、`compute_indirect` 与 `compute_e2e` 的明细行用 `uav=<typed|structured>` 写出实际用的一种。默认堆的缓冲用作 UAV 之前录一条 `COMMON`→`UNORDERED_ACCESS` 的转换，派发之后录一条 `UNORDERED_ACCESS`→`COPY_SOURCE` 再拷到回读堆；只有上传堆到默认堆的预填拷贝依赖隐式提升（拷完之后录 `COPY_DEST`→目的状态）。
   - `compute_root`：三份计算管线状态，根签名都是 1.0 版，各派发 1 组（工作组 1×1×1），结果拷到回读堆比对。
     - `cs_root_uav_raw`：一个根参数，根 UAV `u0`（`SetComputeRootUnorderedAccessView` 给默认堆缓冲的 GPU 地址）。着色器在偏移 0 写 1，读回应为 1。
     - `cs_root_cbv`：两个根参数，根 CBV `b0`（`SetComputeRootConstantBufferView` 给上传堆 256 字节常量缓冲的 GPU 地址，写进的值为 `0x11223344`）与根 UAV `u0`。着色器把该双字写到 `u0`，读回应为 `0x11223344`。
     - `cs_root_constants`：两个根参数，`b0` 上 4 个双字的根常量（`SetComputeRoot32BitConstants`，取值 7、11、13、17）与根 UAV `u0`。着色器把四者之和写到 `u0`，读回应为 48。
   - `compute_table`：一块 4 个描述符的着色器可见 CBV/SRV/UAV 堆，每轮 `SetDescriptorHeaps` 之后用 `SetComputeRootDescriptorTable` 绑表。根签名都是 1.1 版，每张单范围表各占一个根参数。
     - `cs_table_raw`：槽位 0 是原始 UAV（64 KiB 缓冲）。先把偏移 0 从上传堆预填 5，派发 1 组，着色器读 5 写 6，读回应为 6。
     - `cs_table_structured`：槽位 1 是结构化 SRV（步长 4 字节、64 项，第 i 项取 `0x1000+i`），槽位 2 是原始 UAV。SRV 从上传堆拷入后转到只读。派发 1 组，着色器把 SRV 第 0 项写到 `u0`，读回应为 `0x1000`。
     - `cs_table_typed`：槽位 3 是 `R32_UINT` 的类型化 UAV（64 项）。`Dispatch(64,1,1)` 写 `buf[id.x] = id.x + 1`，读回 64 个双字逐个比对。
     - 适配器最高只到核心级时 `cs_table_typed` 一轮不做，打一行 `a<序号> test=compute_table shader=cs_table_typed bind=table SKIP judged=0 reason=core_level`；槽位 3 改建步长 4 的结构化 UAV，用 `cs_table_struct_id` 做同样的 `Dispatch(64,1,1)` 与读回。
     - 建视图的三个入口没有返回值。四个视图建完之后 `GetDeviceRemovedReason` 不是 `S_OK` 时本项失败，原因写 `views removed=0x<8 位>`。
   - `compute_counter`：一块 1 个描述符的着色器可见堆。`cs_counter` 的 `u0` 是带计数器的结构化 UAV（步长 4、64 项，计数器在缓冲的第 4096 字节，数据区 0～255 字节）。派发之前用一块 4 字节的上传堆缓冲把第 4096 字节处的计数器清零（预填拷贝之后从 `COPY_DEST` 转到 `UNORDERED_ACCESS`），再派发 32 组，每次调用 `IncrementCounter` 一次。派发之后从偏移 4096 拷 4 字节到回读堆，读回应为 32。
   - `compute_queues`：一个 1 MiB 的默认堆 UAV 缓冲与一个 1 MiB 的回读堆缓冲。计算队列上用 `cs_table_typed` 派发 5 次：堆里五个类型化 UAV 视图，`FirstElement` 依次为 0、65535、131070、196605、262140，前四次各 65535 组、最后一次 4 组（每维线程组上限 65535），正好写满 262144 个双字。之后在计算列表里录 `UNORDERED_ACCESS`→`COPY_SOURCE`（复制队列访问的缓冲必须处于 `COMMON`，这一转换只能录在计算列表里，录在 COPY 类列表上会被运行时报参数无效），关闭并提交，`Signal` 栅栏到 1。复制队列先 `Wait(fence,1)` 再提交一张拷 1 MiB 的列表并 `Signal` 到 2，`SetEventOnCompletion` 后等 5 s。读回 1 MiB 逐双字比对：每段派发的 x 维从 0 起，第 i 个双字应是它在所在段内的序号加 1。
   - `compute_clear`：一块 4 个描述符的着色器可见 CBV/SRV/UAV 堆，四个默认堆缓冲各 64 个元素：原始视图（`R32_TYPELESS` 加 RAW 标志，256 字节）、`R32_UINT`（256 字节）、`R16G16B16A16_UINT`（512 字节）、`R32_FLOAT`（256 字节）。每种做两轮：整视图清除（`NumRects` 为 0）与元素 8～24 的矩形清除（一个 `D3D12_RECT`，`left` 8、`top` 0、`right` 24、`bottom` 1）。原始、`R32_UINT` 与 `R16G16B16A16_UINT` 用 `ClearUnorderedAccessViewUint`，`R32_FLOAT` 用 `ClearUnorderedAccessViewFloat`（第一轮 1.5、矩形一轮 -2.25，两个都精确可表示）。每轮之后 `UNORDERED_ACCESS`→`COPY_SOURCE` 并拷整段到回读堆，读回逐双字比对：整视图那轮 64 个元素全等于清色，矩形那轮只有区间内的 16 个元素等于新清色、其余保持整视图那一轮的值。`R16G16B16A16_UINT` 的四个 16 位值按 R、G、B、A 打包进一个 8 字节元素，驱动一侧走内部计算着色器。适配器最高只到核心级时只做原始视图的两轮：三种类型化格式不建视图、不清除，各打一行 `a<序号> test=compute_clear fmt=<格式> clear=<uint|float> SKIP judged=0 reason=core_level`，本项的结论只由原始视图的两轮决定。四个视图建完之后设备被移除时本项失败，原因写 `views removed=0x<8 位>`。
   - `compute_indirect`：一块 1 个描述符的着色器可见堆、一个只有一条 `DISPATCH` 参数的命令签名（`ByteStride` 12）、一块 48 字节的上传堆参数缓冲（四条命令的 x 维 16、32、48、64，y 与 z 为 1）、一块 4 字节的上传堆计数缓冲（写 2）与一块 256 字节的上传堆初值缓冲（64 个元素都是 `0xa5a5a5a5`）。两轮各先把 64 个元素从上传堆预填进类型化 `R32_UINT` 的 UAV，再 `ExecuteIndirect`（`MaxCommandCount` 4）：第一轮不给计数缓冲，四条都执行，`cs_table_typed` 写满 64 个元素；第二轮给计数缓冲 2，只执行 x 维 16 与 32 的两条，前 32 个元素是 `id+1`，后 32 个保持 `0xa5a5a5a5`。读回 64 个双字逐个比对。
   - `compute_e2e`：一块 6 个描述符的着色器可见堆（1 MiB 那块 UAV 的五段类型化视图，`FirstElement` 依次为 0、65535、131070、196605、262140，前四段 65535 个元素、最后一段 4 个；另一块 256 字节 UAV 一个视图）与一个 2 个槽的时间戳查询堆。一张计算列表依次录：`SetComputeRootSignature`、`SetPipelineState`、`SetDescriptorHeaps`、两块 UAV 从 `COMMON` 转到 `UNORDERED_ACCESS`、`EndQuery` 时间戳 0、五次 `Dispatch` 写满 1 MiB、`EndQuery` 时间戳 1、1 MiB 那块 UAV 的资源屏障（`UAV` 类型）、`ClearUnorderedAccessViewUint` 清另一块 UAV 的 64 个元素（`0x5a5a5a5a`）、两块 UAV 转到 `COPY_SOURCE`、各拷到回读堆、`ResolveQueryData` 把两个时间戳解析到回读堆。执行后等 5 s，1 MiB 与清除结果两块回读逐双字比对，时间戳按 `GetTimestampFrequency` 折算的时长不超过 1 s。适配器最高只到核心级时，清除的那块 UAV 用原始视图（`R32_TYPELESS` 加 RAW 标志；清除值按 4 字节重复，结果相同），准备行末尾写 `clear_uav=raw`。
   - `compute_loop`：`cs_empty` 与 1.2 版空根签名建一次；循环 200 次，每次建计算管线状态、命令分配器与命令列表，录 `SetComputeRootSignature`、`SetPipelineState` 与 `Dispatch(1,1,1)` 后关闭并释放。循环前后各取一次进程的句柄数与私有字节数。判定只看每次都建出并关闭；两个差值只打印，不判增长。
5. 释放设备，列出进程里与 D3D 有关的模块，打印 `RESULT`。

- 建不成设备时不做子测试：八个子测试各打一行 `TEST <测试名> SKIP a<序号> hr=<建设备的返回值>`，不计入 `pass` 与 `fail`。
- 明细行的前缀是 `D12P-CMP`：
  - 每轮先是建立行：`a<序号> test=<子测试名> shader=<着色器> bind=<root|table> stage=<ok|container|serialize|create|pso> hr=0x<8 位>`。
  - 每轮再是运行行：`a<序号> test=<子测试名> shader=<着色器> dispatch=<x,y,z> close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> got=0x<值> want=0x<值> diff=<不一致的双字个数>`。`got` 是读回区间第一个双字的实际值，`want` 是它的期望值，`diff` 覆盖整个读回区间。
  - `compute_root` 的准备行：`a<序号> test=compute_root stage=setup pass_hr=0x<8 位> buf_hr=0x<8 位> map_hr=0x<8 位> cbv_gpu=0x<地址>`。
  - `compute_table` 的准备行：`a<序号> test=compute_table stage=setup pass_hr=0x<8 位> buf_hr=0x<8 位> map_hr=0x<8 位> heap_hr=0x<8 位> increment=<字节> heap_gpu=0x<地址>` 与 `test=compute_table stage=views removed=0x<8 位> uav=<typed|structured>`。
  - `compute_counter` 的准备行：`a<序号> test=compute_counter stage=setup pass_hr=0x<8 位> buf_hr=0x<8 位> map_hr=0x<8 位> heap_hr=0x<8 位> increment=<字节> heap_gpu=0x<地址>` 与 `test=compute_counter stage=views removed=0x<8 位>`。
  - `compute_queues` 的准备行：`a<序号> test=compute_queues stage=setup pass_hr=0x<8 位> pass_copy_hr=0x<8 位> buf_hr=0x<8 位> heap_hr=0x<8 位> rs_hr=0x<8 位> increment=<字节> heap_gpu=0x<地址> uav=<typed|structured> shader=<着色器>`；运行行另有一行 `a<序号> test=compute_queues stage=run close_hr=0x<8 位>,0x<8 位> signal_hr=0x<8 位>,0x<8 位> wait_fence_hr=0x<8 位> set_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> got=0x<值> diff=<不一致的双字个数> bytes=<字节>`。
  - `compute_clear` 的准备行：`a<序号> test=compute_clear stage=setup pass_hr=0x<8 位> buf_hr=0x<8 位> heap_hr=0x<8 位> increment=<字节> heap_gpu=0x<地址> removed=0x<8 位>`；每轮一行 `a<序号> test=compute_clear fmt=<raw|r32_uint|rgba16_uint|r32_float> clear=<uint|float> rect=<左>,<右> close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> got=0x<值> diff=<不一致的双字个数>`，整视图那轮 `rect=0,0`；没有做的格式各一行 `a<序号> test=compute_clear fmt=<格式> clear=<uint|float> SKIP judged=0 reason=core_level`。
  - `compute_indirect` 的准备行：`a<序号> test=compute_indirect stage=setup pass_hr=0x<8 位> buf_hr=0x<8 位> map_hr=0x<8 位> heap_hr=0x<8 位> sig_hr=0x<8 位> stride=<字节> rs_hr=0x<8 位> stage=<ok|container|serialize|create|pso> increment=<字节> heap_gpu=0x<地址> uav=<typed|structured> shader=<着色器>`；每轮一行 `a<序号> test=compute_indirect stage=run count=<none|2> commands=<条数> stride=<字节> close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_hr=0x<8 位> got=0x<值> diff=<不一致的双字个数>`。
  - `compute_e2e` 的准备行：`a<序号> test=compute_e2e stage=setup pass_hr=0x<8 位> buf_hr=0x<8 位> qheap_hr=0x<8 位> heap_hr=0x<8 位> rs_hr=0x<8 位> stage=<ok|container|serialize|create|pso> increment=<字节> heap_gpu=0x<地址> uav=<typed|structured> shader=<着色器> clear_uav=<typed|raw>`；运行行 `a<序号> test=compute_e2e stage=run close_hr=0x<8 位> fence_hr=0x<8 位> wait=<等待结果> read_a_hr=0x<8 位> got_a=0x<值> diff_a=<不一致的双字个数> read_b_hr=0x<8 位> got_b=0x<值> diff_b=<不一致的双字个数> read_ts_hr=0x<8 位> t0=<计数> t1=<计数> freq=<Hz> delta_us=<微秒>`。
  - `compute_loop` 的行：`a<序号> test=compute_loop n=<次数> ok=<建出次数> failed=<失败次数> first_fail=<pso|alloc|list|close>:0x<8 位> rs_hr=0x<8 位> stage=<根签名失败的一步> handles=<前>-><后> private_bytes=<前>-><后>`。
- `wait=` 是 `WaitForSingleObject` 的返回值：`0` 表示等到，`258` 表示 5 s 超时。`stage` 取 `ok` 时建立成功，否则是失败发生的一步。
- 本子命令不开窗口，不在屏幕上绘制。根签名、管线状态、描述符堆、缓冲与队列用完即释放。

## `-hang` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器，目标与 `-device` 相同：硬件适配器；给 `-warp` 时只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器先按保护规则判断：`-warp` 而不带 `-dry` 时整组打一行 `SKIP reason=warp_needs_dry`，不建设备；其余情形建设备，硬件适配器上不带 `-dry` 时还要查进程里有没有装载 `rk3588gpu_umd12.dll`，没有时释放设备并打一行 `SKIP reason=not_this_driver`。
4. 建设备之前经 `D3D12GetDebugInterface` 取 `ID3D12DeviceRemovedExtendedDataSettings`，把自动面包屑与页错误都设成 `D3D12_DRED_ENABLEMENT_FORCED_ON`；照 `-queue` 的等级按 `1_0_CORE` 建一次设备，打印 `D12P-CREATE` 行（含耗时）。
5. 起看门狗：一个线程等"超时 + 60000 ms"，到时写一行 `D12P-HANG WATCHDOG step=<当前步> elapsed_ms=<毫秒>` 与 `RESULT pass=? fail=? exit=4`，再以退出码 4 终止进程，不执行 DLL 卸载。看门狗无法启动时打 `SKIP reason=no_watchdog`，本适配器不派发。
6. 依次运行下面十六步（`-dry` 与 `-remove` 决定其中几步判 `PASS` 还是 `INFO`），每步一行 `D12P-HANG`：

   | 步骤 | 做什么 | PASS 的条件 |
   |---|---|---|
   | `dred_settings` | 取 DRED 设置接口并强制打开自动面包屑与页错误 | 取到接口 |
   | `device` | 按 `1_0_CORE` 建设备 | 建设备返回 `S_OK` |
   | `existing_heaps` | 查 `D3D12_FEATURE_EXISTING_HEAPS`，打印返回码与 `supported` | `INFO`，不计入 |
   | `wbi_support` | 查 `D3D12_FEATURE_D3D12_OPTIONS3`，打印返回码与 `WriteBufferImmediateSupportFlags` | `INFO`，不计入 |
   | `open_existing_heap` | 取 `ID3D12Device3`，`VirtualAlloc` 64 KiB 之后调 `OpenExistingHeapFromAddress` 建堆，成功时打印堆的大小、`Type`、`CPUPageProperty`、`MemoryPoolPreference` 与 `Flags`，随后释放堆并 `VirtualFree` | `INFO`，不计入；失败时行内写 `qi_hr`、`hr` 与内存是否取到 |
   | `hang_submit` | 建 4 字节的默认堆 UAV 缓冲，经上传缓冲把初值写成 `0x12345678`；在计算队列上提交 `d12p_hang_list`：拷进缓冲、转到 `UNORDERED_ACCESS`、派发 1 组；`-dry` 时再转到 `COPY_SOURCE` 并拷进回读缓冲。另录好、关好第二张列表留给 `submit_after_removed` | 各调用不失败 |
   | `fence_wait` | 等栅栏到 1 的完成事件，上限是 `-hang` 的毫秒数 | 限时内返回，且完成值在 `-dry` 时为 1、板上不小于 1。板上这时读到的值只打印：硬件调度下系统可能先按完成处理排在挂死提交之后的 `Signal`，随后才置设备移除，完成事件到达时栅栏是 1 |
   | `fence_after_removed` | 只板上：每 10 ms 取一次 `GetDeviceRemovedReason`，直到不是 `S_OK` 或等满上限（`-hang` 的毫秒数与 30000 中较小者），再读一次栅栏 | 设备已移除，且栅栏为 `0xFFFFFFFFFFFFFFFF`（D3D12 的约定：设备移除之后 `GetCompletedValue` 回 `UINT64_MAX`）；`-dry` 时 `INFO skipped=dry` |
   | `dry_value` | `-dry` 时从回读缓冲读第一个双字，与探针按同一条线性同余式在 C 里计算出的值比较（上界 4096、初值 `0x12345678`，结果为 `0x6E7CA678`）；不带 `-dry` 时这一行打一行 `INFO step=dry_value skipped=not_dry`，不计入 `pass` | 两个值相等 |
   | `remove_device` | 只 `-remove`：取 `ID3D12Device5` 并调 `RemoveDevice` | 取接口成功 |
   | `removed_reason` | `GetDeviceRemovedReason` | `-dry` 时为 `S_OK`；板上为 `0x887A0005`、`0x887A0006`、`0x887A0007` 之一；`-remove` 时 `INFO`，只打印（`RemoveDevice` 的说明页没有写之后的移除原因） |
   | `breadcrumbs` | 取 `ID3D12DeviceRemovedExtendedData` 的自动面包屑输出，先把链表里的每个节点原样打印一行（见下文的节点行），再按 A 或 W 名字 `d12p_hang_list` 找节点，读节点数、`BreadcrumbCount`、`*pLastBreadcrumbValue` 与那个下标处的操作码 | 板上：输出成功、找到节点、`last` 不小于 1 且小于 `count`、操作码是 `DISPATCH`（6）；`-dry` 时设备没有移除，要求返回 `DXGI_ERROR_NOT_CURRENTLY_AVAILABLE`（`0x887A0022`）；`-remove` 时要求返回 `S_OK`，节点与计数只打印 |
   | `page_fault` | 取 `GetPageFaultAllocationOutput`，打印返回码与地址 | `INFO`，不计入 |
   | `submit_after_removed` | 只板上：对旧队列再交第二张列表两次，再取一次移除原因，打印进程仍在与原因 | `INFO`，不计入；`-dry` 时打 `INFO skipped=dry` |
   | `release` | 按相反次序释放全部对象，打印设备最后一次 `Release` 的返回值 | 返回值为 0 |
   | `recover` | 在同一适配器上新建设备，计算着色器把 1024 个 uint 写成 `i * 3 + 1`，读回逐个比对 | 全部相符；不符时写第一个不符的下标、期望与实际 |

7. 停看门狗，释放句柄。组末的 `RESULT` 行由 main 打印。

- `-hang` 不输出 `TEST` 行，判定按每一步的结果计：`PASS` 与 `FAIL` 计入 `RESULT` 的 `pass` 与 `fail`，`INFO` 不计入。
- 明细行的前缀是 `D12P-HANG`：`a<序号> step=<步骤> <PASS|FAIL|INFO> <详情>`。`breadcrumbs` 一步之前，运行时交出的每个节点另写一行 `a<序号> node=<序号> …`（字段见 [reference.md](reference.md) 的"`-hang` 的输出行"），不带 `step=`，不计入；节点数为 0 时没有这种行。失败时的详情写出失败那一步、相关的返回码与对象。
- 各输出字段的含义：`bound` 是循环上界（板上为 `0xFFFFFFFF`，`-dry` 为 4096），`mask` 是下标掩码（0 表示每次落在同一个元素），`wait_ms` 是等待上限，`completed` 与 `want` 是完成值与期望值，`nodes` 与 `found` 是面包屑链表里的节点数与是否找到 `d12p_hang_list`，`count` 与 `last` 是 `BreadcrumbCount` 与 `*pLastBreadcrumbValue`，`refs` 是设备最后一次 `Release` 的返回值。`existing_heaps` 的 `supported` 是这一项的回答；`wbi_support` 的 `flags` 是 `D3D12_COMMAND_LIST_SUPPORT_FLAGS` 的位；`open_existing_heap` 的 `size`、`type`、`cpu_page`、`pool` 与 `flags` 取自建出的堆的描述，`mem` 表示 64 KiB 的系统内存是否取到。
- 退出码：`0` 表示 `fail=0`；`1` 表示有探针自身的错误；`2` 表示参数错误；`4` 表示看门狗终止了进程。
- 不带 `-dry` 的 `-hang` 会让 GPU 整卡复位：复位前打开的上下文全部失效，桌面会短暂黑屏并重画。只在开发板上、软件调度下、单独时段运行，判据见[设备移除与恢复的测试](../../integration/device-removed/testing.md)的"B 段"。
- 本子命令不开窗口，不在屏幕上绘制。

## `-bgp` 的步骤

1. 打印进程与系统。
2. 用 DXGI 枚举适配器，目标与 `-device` 相同：硬件适配器；给 `-warp` 时只有 WARP 适配器。打印 `D12P-ADAPTER` 行。
3. 对每个目标适配器先按 `11_0` 调用 `D3D12CreateDevice`，建不成（或给出 `-core`）时退回 `1_0_CORE`；每次尝试输出 `D12P-CREATE` 行（含 `loaded=`、`unloaded=` 与耗时 `us=`）。两个等级都建不成设备时对四项输出 `TEST <名> SKIP a<n> hr=0x<8 位> reason=no_device` 并继续下一个适配器。
4. 依次运行四个子测试，每项先写出 `D12P-BGP a<序号> test=<名> ...` 取值行，再写出 `TEST <名> PASS|FAIL|SKIP` 判定行：
   - `bgp_caps`：调用 `CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6)`，打印 `BackgroundProcessingSupported=<0|1>`；`PASS` 只要求查询成功。
   - `bgp_mode`：`QueryInterface` 取 `ID3D12Device6`（取不到时输出 `stage=qi_device6 hr=0x<8 位> reason=no_device6` 并为 `bgp_mode`、`bgp_commit`、`bgp_disable` 依次写出 `TEST <名> SKIP a<n> hr=0x<8 位> reason=no_device6`，随后释放设备）；取到后将 `further` 预置 `TRUE` 并调用 `SetBackgroundProcessingMode(ALLOWED, KEEP_ALL, NULL, &further)`，打印 `hr` 与 `further`。
   - `bgp_commit`：按 `-compute` 既有的 `cs_root_uav_raw` 着色器建一份根签名与计算管线状态（记录 `pso_us` / `pso_ms`），`CreateEventW` 建事件后调用 `SetBackgroundProcessingMode(ALLOWED, COMMIT_RESULTS, hEvent, &further)`，随即 `WaitForSingleObject(hEvent, 5000)`，打印等待返回值与等待耗时（毫秒与微秒），最后关闭事件并释放管线状态。
   - `bgp_disable`：调用 `SetBackgroundProcessingMode(DISABLE_BACKGROUND_WORK, KEEP_ALL, NULL, NULL)` 打印 `disable_hr`，再按 `cs_root_constants` 建一份计算管线状态并释放，最后调用 `SetBackgroundProcessingMode(ALLOWED, KEEP_ALL, NULL, &further)` 恢复允许模式；各项返回值只记录，计入 `PASS`。
5. 核对 `GetDeviceRemovedReason`（非 `S_OK` 时打印一行），释放 `ID3D12Device6` 与 `ID3D12Device`。组末的 `RESULT pass=<n> fail=<n> exit=<n>` 行由 `main` 打印。

- 明细行的前缀是 `D12P-BGP`：四项格式与字段见[后台处理的参考](../../loading/background/reference.md#新组取值行（%60d3d12probe%20-bgp%60）)。
- 本子命令不开窗口，不在屏幕上绘制。

## 判定

| 测试名 | 通过的条件 |
|---|---|
| `enum_dxgi` | DXGI 枚举成功，至少一个适配器（`-warp` 下判 `EnumWarpAdapter` 成功）；只在 `-caps` 下判 |
| `enum_dxcore` | DXCore 工厂建立成功；四个属性的列表都取得；只在 `-caps` 下判 |
| `kmt_umdname` | 每个适配器都能打开；四项查询都有结果（文件名或状态码）；只在 `-caps` 下判 |
| `create` | 每次 `D3D12CreateDevice` 都返回（不崩溃）；返回值逐行打印；只在 `-caps` 下判 |
| `device_loop` | `-device` 的每次建拆都建出（预热的失败也计入）；没有适配器建出过设备时不判 |
| `devloop` | `-devloop` 的预热与每次建拆都建出；没有适配器建出过设备时不判 |
| `mem_heap` | 十次 `CreateHeap`（五种堆 × 两种对齐）都返回 `S_OK`；适配器最高只到核心级、且 `ComputeOnlyCustomHeapSupported` 为假时只判默认、上传、回读三种的六次，两种自定义堆的四次不判；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_alloc_info` | 1 与 65536 字节的大小是 65536，65537 字节是 131072；三次的对齐都是 65536；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_gva` | 两个提交缓冲都建出；地址都非 0、64 KiB 对齐，差值不小于 65536；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_upload` | 上传堆的 64 KiB 提交缓冲建出；写入与读回两次映射都成功；读回的 65536 字节与图样一致；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_readback` | 回读堆的提交缓冲同上；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_placed` | 128 KiB 的堆（自定义 L0 写合并堆；适配器最高只到核心级时是上传堆）与四个 64 KiB 放置缓冲都建出；偏移 0 与 64 KiB 两个缓冲的地址非 0 且相差 65536；同一偏移的两个缓冲经映射写入与读回一致；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_resident` | 提交缓冲建出、写入映射成功；`Evict` 与 `MakeResident` 都成功；读回内容与图样一致；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_budget` | `IDXGIAdapter3` 可查；64 MiB 堆建出；建堆前后本地与非本地两段的 `QueryVideoMemoryInfo` 都成功。`Budget` 与 `CurrentUsage` 只打印，不判取值；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_tight_caps` | 特性 54 的 `CheckFeatureSupport` 查询成功且 `SupportTier` 为 1 及以上。查询失败时打 `SKIP`（`reason=runtime_no_feature_54` 与 `hr`），`SupportTier` 为 0 时打 `SKIP`（`reason=runtime_tight_alignment_tier_0 tier=0`），不判；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_tight_info` | `Width` 1、100、256、257、65537 的紧密缓冲各查出分配信息：对齐都是 256，大小依次为 256、256、256、512、65792，同一描述查两次结果相同。不带标志的 `Width=100` 对照行只打印，不判；特性 54 不可用时打 `SKIP`，不判；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_tight_placed` | 64 KiB 的默认堆缓冲堆与三块紧密放置缓冲都建出；三个地址非 0，`delta01` 为 256、`delta12` 为 65024；三段的上传、拷贝与读回都成功，`mismatch0`、`mismatch1`、`mismatch2` 都为 0；特性 54 不可用时打 `SKIP`，不判；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_tight_tex` | 三个描述各查出分配信息：`tight` 与 `plain` 的对齐是 4096，`tight_rt` 是 65536，大小只打印；特性 54 不可用时打 `SKIP`，不判；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_heap_caps` | `D3D12_FEATURE_ARCHITECTURE1`（`NodeIndex=0`）查询成功。其余五项只打印，查询失败的一项字段为 -1；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_gpu_upload` | `GetCustomHeapProperties(0, D3D12_HEAP_TYPE_GPU_UPLOAD)` 返回的 `CPUPageProperty` 与 `MemoryPoolPreference` 等于按 `ARCHITECTURE1` 换算的值（UMA 且缓存一致时写回与 L0，UMA 不缓存一致时写合并与 L0，非 UMA 时写合并与 L1）。`GPUUploadHeapSupported` 为真时 64 KiB 的 GPU 上传缓冲建出，CPU 写、GPU 读一轮的 FNV-1a 为 `0x37929dc5`、GPU 写、CPU 读一轮为 `0x83d09dc5`，不一致字节共 0；为假时同一个缓冲无法创建。适配器最高只到核心级时判的是不带 `ALLOW_UNORDERED_ACCESS` 的缓冲，带该标志的一次不判。带共享标志的同类堆只打印返回值；判定用的缓冲在核心级设备上仍无法创建时打 `SKIP reason=core_feature_level_no_custom_heap`，不判；只在 `-mem` 下判；`OPTIONS16` 查询失败时建堆一项不判；建不成设备时打 `SKIP`，不判 |
| `mem_write_watch` | 默认堆带 `ALLOW_ONLY_BUFFERS \| ALLOW_WRITE_WATCH`（0x2c0）无法创建。五种 CPU 可见的堆中建出的每一种，偏移 0 的缓冲都建出、映射成功、数据拷贝的 FNV-1a 为 `0x83d09dc5`；`GetWriteWatch` 返回 0 时页数为 3、页大小为 4096、偏移是 `0x0`、`0x5000`、`0xf000`，复位后再查为 0 页。无法创建堆的种类只打印、不判；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_manual_track` | `ManualWriteTrackingResourceSupported` 为假时 0x20c0 的上传堆无法创建；为真或查询失败时只打印返回值；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_existing_wb` | 128 KiB 的写回缓存内存经 `OpenExistingHeapFromAddress` 打开成功，`GetDesc` 与 WARP 实测值一致：`Type=4`、`CPUPageProperty=3`、`MemoryPoolPreference=1`、`Flags=0x421`、`SizeInBytes=131072`；偏移 0 与 64 KiB 的两个带 `ALLOW_CROSS_ADAPTER` 的放置缓冲建出；GPU 读的两段 FNV-1a 为 `0x22389dc5`、`0x0b789dc5`，GPU 写之后经应用的地址读到的两段为 `0x83d09dc5`、`0x41f29dc5`，两处不一致字节数都为 0。不带跨适配器标志的放置缓冲、经运行时映射读回的内容与映射指针是否等于应用的地址都只打印、不判；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_existing_wc` | 同上，`CPUPageProperty` 的期望是 2（`WRITE_COMBINE`）。运行时拒绝 `PAGE_WRITECOMBINE` 的内存打开时打 `SKIP` 并写 `open_hr`，不判：运行时对写合并内存的规则没有文档；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `mem_existing_map` | 同上，内存来自匿名文件映射，`CPUPageProperty` 的期望是 3，`SizeInBytes` 等于文件映射的大小（131072）；只在 `-mem` 下判；建不成设备时打 `SKIP`，不判 |
| `pso_empty` | 1.2 版空根签名与 `cs_empty` 的计算管线状态创建成功。只在 `-pso` 下判。设备无法创建时打 `SKIP`，不判 |
| `pso_rsig` | 1.0、1.1、1.2 三个含四类参数的根签名都创建成功；64 个双字创建成功；65 个双字被序列化或创建拒绝，并打印 `hr`。只在 `-pso` 下判。设备无法创建时打 `SKIP`，不判 |
| `pso_root` | 根 UAV、根 CBV、根常量三份计算管线状态都创建成功。只在 `-pso` 下判。设备无法创建时打 `SKIP`，不判 |
| `pso_loop` | 不判定。打印 200 次建拆前后的私有字节数。设备无法创建时打 `SKIP`，不判 |
| `pso_tables` | 结构化 SRV、原始 UAV、类型化 UAV、表里的 CBV 四份计算管线状态都创建成功；无界 SRV 一份在资源绑定层级 2 以上须创建成功，在层级 1 或层级查询失败时须由 `CreateRootSignature` 以 `E_INVALIDARG` 拒绝（运行时在调用驱动之前拒绝 [推断]，依据见"`-pso` 的步骤"）。只在 `-pso` 下判。设备无法创建时打 `SKIP`，不判 |
| `pso_counter` | `cs_counter` 与带计数器的 `u0` 描述符表创建成功。只在 `-pso` 下判。设备无法创建时打 `SKIP`，不判 |
| `pso_limits` | `cs_limits`（1024×1×1，32768 字节 `groupshared`）与 `u0` 描述符表创建成功。只在 `-pso` 下判。设备无法创建时打 `SKIP`，不判 |
| `pso_wave` | `cs_wave` 与 `u0` 描述符表创建成功。只在 `-pso` 下判。设备无法创建时打 `SKIP`，不判 |
| `pso_int64` | `OPTIONS1` 查询成功；`Int64ShaderOps` 为 1 时，`cs_int64` 与 `u0` 描述符表创建成功。查询成功且 `Int64ShaderOps` 为 0 时打 `SKIP`，并打印 `WaveOps` 与 `Int64ShaderOps`，不判。设备无法创建时也打 `SKIP`，不判 |
| `que_create` | 计算与复制队列都建出，`GetDesc` 的类型与请求相同；直接队列只打印，不判；只在 `-queue` 下判；建不成设备时打 `SKIP`，不判 |
| `que_fence_cpu` | 计算队列与栅栏都建出；队列 `Signal` 与 `SetEventOnCompletion` 成功；`WaitForSingleObject` 在 5 s 内返回 `WAIT_OBJECT_0`；CPU `Signal` 后 `GetCompletedValue` 为 2；只在 `-queue` 下判；建不成设备时打 `SKIP`，不判 |
| `que_order` | 计算到复制、复制到计算与 CPU 解除三个方向都满足：100 ms 时 F2 为 0，释放 F1 后 F2 在 5 s 内为 1；只在 `-queue` 下判；建不成设备时打 `SKIP`，不判 |
| `que_ts` | 计算队列的 `GetTimestampFrequency` 成功且频率大于 0；两次 `GetClockCalibration` 都成功；两段时长都不为 0；两段时长的 `diff_permille` 不超过 10（1%）；复制队列的频率取不到时打 `SKIP`，不计入；只在 `-queue` 下判；建不成设备时打 `SKIP`，不判 |
| `que_prio` | `D3D12_COMMAND_QUEUE_PRIORITY_HIGH` 的计算队列建出；`GLOBAL_REALTIME` 的返回值只打印，不判；只在 `-queue` 下判；建不成设备时打 `SKIP`，不判 |
| `que_resident` | 栅栏建出；`MakeResident` 与 `Evict` 都回 `S_OK`；只在 `-queue` 下判；建不成设备时打 `SKIP`，不判 |
| `que_loop` | 200 次建拆计算队列都建出；句柄数与私有字节数的差值只打印，不判增长；只在 `-queue` 下判；建不成设备时打 `SKIP`，不判 |
| `bind_heaps` | 十二次 `CreateDescriptorHeap` 都返回 `S_OK`：四类 CPU 侧堆各 1 个与 4096 个，着色器可见 CBV/SRV/UAV 堆 1 个与 1,000,000 个，着色器可见采样器堆 1 个与 2048 个。视图堆 1,000,001 个、采样器堆 2049 个、着色器可见的 RTV 与 DSV 只打印 `hr`，不计入本项。适配器最高只到核心级时，采样器、RTV 与 DSV 堆只打印 `hr`，不计入本项，须返回 `S_OK` 的是 CBV/SRV/UAV 堆的四次（运行时在调用驱动之前拒绝这三类堆 [推断]，依据见"`-bind` 的步骤"）。只在 `-bind` 下判。建不成设备时打 `SKIP`，不判 |
| `bind_handles` | 四类 `GetDescriptorHandleIncrementSize` 都大于 0。两块各 1 个描述符的着色器可见 CBV/SRV/UAV 堆都建出，CPU 起点与 GPU 起点都非 0，两段 GPU 句柄区间不相交。一块 CPU 侧 CBV/SRV/UAV 堆建出，CPU 起点非 0。CPU 侧堆的 GPU 起点只打印。只在 `-bind` 下判。建不成设备时打 `SKIP`，不判 |
| `bind_loop` | 不判定。打印 1,000,000 个描述符的着色器可见视图堆建拆 20 次、以及 4096 个描述符的 CPU 侧堆建拆 200 次，两段前后的句柄数与私有字节数。建不成设备时打 `SKIP`，不判 |
| `bind_views` | 65536 字节的上传堆提交缓冲与默认堆提交缓冲都建出，GPU 地址都非 0。16 个描述符的 CPU 侧 CBV/SRV/UAV 堆建出，增量大于 0。槽位 0～10 的 11 个视图写入之后，`GetDeviceRemovedReason` 为 `S_OK`（适配器最高只到核心级时槽位 5、6 不建，写入的是其余 9 个）。缓冲或堆建不成、增量为 0 时不写视图，记失败。只在 `-bind` 下判。建不成设备时打 `SKIP`，不判 |
| `bind_copy` | 三块各 16 个描述符的 CBV/SRV/UAV 堆都建出，增量大于 0。两次 `CopyDescriptorsSimple` 与一次 `CopyDescriptors` 之后，`copies` 为 3，且 `GetDeviceRemovedReason` 为 `S_OK`。堆建不成或增量为 0 时不拷贝，记失败。只在 `-bind` 下判。建不成设备时打 `SKIP`，不判 |
| `bind_resident` | 着色器可见的 CBV/SRV/UAV 堆、着色器可见的采样器堆、CPU 侧的 CBV/SRV/UAV 堆各 1 个都建出。每块的 `MakeResident` 与 `Evict` 都返回 `S_OK`。适配器最高只到核心级时采样器堆一块只打印，不计入本项。只在 `-bind` 下判。建不成设备时打 `SKIP`，不判 |
| `cmd_alloc` | 计算与复制两类各建出分配器与列表；建列表、`Close`、`Reset` 与再次 `Close` 都成功；第一张列表的执行加立即复位都成功且栅栏在 5 s 内到达；同一分配器在第一张拆掉后给第二张，其 `Close`、`Reset` 与再 `Close` 成功；1000 次建拆列表全部建出并关闭；只在 `-cmd` 下判；建不成设备时打 `SKIP`，不判 |
| `cmd_copy` | 三个缓冲与两个分配器、两个队列、两张列表都建出；上传堆写入映射成功；四轮（计算队列整段链、偏移 1/3 长度 5、`CopyResource` 整段、复制队列整段链）的 `Close`、执行、栅栏等待与读回映射都成功且 `diff` 为 0；只在 `-cmd` 下判；建不成设备时打 `SKIP`，不判 |
| `cmd_wbi` | 分配器、队列、两个缓冲与 `ID3D12GraphicsCommandList2` 列表都建出（前四项都建出、`CreateCommandList` 返回 `E_NOINTERFACE` 时打 `SKIP`，不判；其余失败记 `FAIL`）；16 个立即写入与拷贝的列表关闭、执行、栅栏等待与读回映射都成功且 16 个双字 `diff` 为 0。三种模式都写入；运行时对驱动不支持的 MARKER 模式按 DEFAULT 落盘，判定只看写进的值；只在 `-cmd` 下判；建不成设备时打 `SKIP`，不判 |
| `cmd_barrier` | 分配器、队列、列表与三个缓冲都建出；三轮（转换屏障的链、拆分屏障一对、资源为空的 UAV 屏障）的关闭、执行、栅栏等待与读回映射都成功且 `diff` 为 0；只在 `-cmd` 下判；建不成设备时打 `SKIP`，不判 |
| `cmd_ts` | 计算队列一轮的分配器、队列、列表、`TIMESTAMP` 查询堆与回读缓冲都建出；拷贝与解析两轮的关闭与栅栏等待都成功；`GetTimestampFrequency` 成功且大于 0；读回 `t1 ≥ t0` 且折算时长不超过 1 s；`CopyQueueTimestampQueriesSupported` 为真时复制队列一轮（`COPY_QUEUE_TIMESTAMP` 堆）同判，为假时打 `SKIP` 不计入，`OPTIONS3` 查询失败记 `FAIL`；只在 `-cmd` 下判；建不成设备时打 `SKIP`，不判 |
| `cmd_ts_unwritten` | 分配器、队列、列表、查询堆与回读缓冲都建出、预填映射成功；关闭与栅栏等待成功；`GetDeviceRemovedReason` 为 `S_OK`；下标 0 读回的不是填充值；`unwritten_cd` 只打印、不判（D3D12 不规定从未写过的下标）；只在 `-cmd` 下判；建不成设备时打 `SKIP`，不判 |
| `cmd_reuse` | 分配器、队列、列表与两个缓冲都建出；同一张已关闭的列表两次执行的栅栏等待与读回比对都成功且 `diff` 为 0；分配器复位后复位列表再录、执行与比对成功；只在 `-cmd` 下判；建不成设备时打 `SKIP`，不判 |
| `cmd_loop` | 200 次建拆分配器与列表全部建出并关闭；句柄数与私有字节数的差值只打印，不判增长；只在 `-cmd` 下判；建不成设备时打 `SKIP`，不判 |
| `compute_root` | 设备建出；三份计算管线状态的根签名与管线状态都建出；三轮的 `Close`、执行、栅栏等待（5 s）与读回映射都成功，读回值依次为 1、`0x11223344` 与 48。只在 `-compute` 下判；建不成设备时打 `SKIP`，不判 |
| `compute_table` | 设备建出；着色器可见堆、根签名与三份管线状态都建出；三张表的 `Close`、执行、栅栏等待与读回映射都成功，读回值依次为 6、`0x1000`，写 `id+1` 的一轮 64 个双字的 `diff` 为 0（类型化的写法；适配器最高只到核心级时是结构化的写法）。四个视图建完之后 `GetDeviceRemovedReason` 须为 `S_OK`。只在 `-compute` 下判；建不成设备时打 `SKIP`，不判 |
| `compute_counter` | 设备建出；着色器可见堆、根签名与管线状态都建出；视图建完之后设备未移除；32 组的派发、执行、栅栏等待与读回映射都成功，计数器读回为 32。只在 `-compute` 下判；建不成设备时打 `SKIP`，不判 |
| `compute_queues` | 两个队列与两张列表都建出；计算队列五次派发的列表与复制队列拷贝的列表都关闭并提交；两个 `Signal`、复制队列的 `Wait` 与 `SetEventOnCompletion` 都成功；5 s 内等到完成值 2；1 MiB 的回读映射成功且 262144 个双字的 `diff` 为 0。只在 `-compute` 下判；建不成设备时打 `SKIP`，不判 |
| `compute_clear` | 设备建出；四个缓冲、着色器可见堆与四个视图都建出。八轮的 `Close`、执行、栅栏等待与读回映射都成功；整视图一轮 64 个元素全等于清色，矩形一轮只有元素 8～23 等于新清色、其余保持整视图那一轮的值。视图建完之后 `GetDeviceRemovedReason` 须为 `S_OK`。适配器最高只到核心级时只建原始视图、只判它的两轮。只在 `-compute` 下判；建不成设备时打 `SKIP`，不判 |
| `compute_indirect` | 设备建出；缓冲、上传堆参数与计数缓冲、命令签名（步长 12）、着色器可见堆、根签名与管线状态都建出；两轮的 `Close`、执行、栅栏等待与读回映射都成功；无计数缓冲一轮 64 个元素为 `id+1`，计数 2 一轮前 32 个为 `id+1`、后 32 个为 `0xa5a5a5a5`。只在 `-compute` 下判；建不成设备时打 `SKIP`，不判 |
| `compute_e2e` | 设备建出；两块 UAV 与三块回读缓冲、查询堆、着色器可见堆、根签名与管线状态都建出；列表的 `Close`、执行与栅栏等待（5 s）都成功；1 MiB 与清除结果两块回读的 `diff` 都为 0；时间戳的两个计数读回、频率大于 0、`t1 ≥ t0` 且折算的时长不超过 1 s。只在 `-compute` 下判；建不成设备时打 `SKIP`，不判 |
| `compute_loop` | 200 次建拆计算管线状态、分配器与列表全部建出并关闭；句柄数与私有字节数的差值只打印，不判增长。只在 `-compute` 下判；建不成设备时打 `SKIP`，不判 |
| `bgp_caps` | 设备建出（`11_0`，建不成或给了 `-core` 退回 `1_0_CORE`）；`CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS6)` 返回成功并打印 `BackgroundProcessingSupported`（只打印，不判取值）。只在 `-bgp` 下判；建不成设备时输出 `SKIP`，不判 |
| `bgp_mode` | `QueryInterface` 取 `ID3D12Device6`（取不到时本项及后续项整组输出 `SKIP reason=no_device6`）；`further` 预置 `TRUE`，`SetBackgroundProcessingMode(ALLOWED, KEEP_ALL, NULL, &further)` 返回 `S_OK` 并打印 `further`（本驱动期望为 `0`，WARP 只记录）。只在 `-bgp` 下判；建不成设备时输出 `SKIP`，不判 |
| `bgp_commit` | 计算管线状态（`cs_root_uav_raw`）与事件句柄建出；`SetBackgroundProcessingMode(ALLOWED, COMMIT_RESULTS, hEvent, &further)` 返回 `S_OK` 且 `WaitForSingleObject(hEvent, 5000)` 返回 `WAIT_OBJECT_0`；打印建管线耗时与等待耗时。只在 `-bgp` 下判；建不成或取不到 `ID3D12Device6` 时输出 `SKIP`，不判 |
| `bgp_disable` | 只记录，不判失败：`SetBackgroundProcessingMode(DISABLE_BACKGROUND_WORK, KEEP_ALL, NULL, NULL)`、建 `cs_root_constants` 计算管线状态并恢复 `ALLOWED`，打印各 `hr` 后直接计入 `PASS`。只在 `-bgp` 下判；建不成或取不到 `ID3D12Device6` 时输出 `SKIP`，不判 |

- `SKIP` 不计入 `RESULT` 的 `pass` 与 `fail`：建设备失败是被测结果。`-pso`、`-mem` 与 `-bind` 相同。`-pso` 另有 `pso_int64` 在 `Int64ShaderOps` 为 0 时的 `SKIP`。`-mem` 的四个紧密对齐项在特性 54 不可用时打 `SKIP`，原因写在 `TEST` 行（`runtime_no_feature_54` 或 `runtime_tight_alignment_tier_0`）。`-cmd` 的两处 `SKIP` 相同：`cmd_wbi` 在分配器、队列与两个缓冲都建出、`CreateCommandList` 返回 `E_NOINTERFACE` 时，`cmd_ts` 复制队列一轮在 `CopyQueueTimestampQueriesSupported` 为假时；都不计入。`-compute` 在适配器最高只到核心级时的 `SKIP` 写在明细行里（`compute_table` 的类型化一轮与 `compute_clear` 的三种类型化格式），这两项的 `TEST` 行仍然判定。
- 设备在一个子测试里被移除之后，后面的子测试在新设备上运行（见"子测试的运行与换设备"）；换不出设备的子测试记 `FAIL`，不打 `SKIP`：没有测到不能当作通过。
- `-hang` 不经这个运行器：它按自己的十六步运行（见"`-hang` 的步骤"），`recover` 一步另建一台设备，没有换设备机制。

## 构建

- 源码 `mesa/tests/d3d12probe/d3d12probe.c`、拆出的 `d3d12probe_core.c`、`d3d12probe_device.c`、`d3d12probe_usage.c`、私有头 `d3d12probe_priv.h` 与同目录的 `d3d12probe_*.h`，登记在 `mesa/tests/build-tests.ps1`，编 ARM64、x64 与 x86 三份。x86 版给 32 位进程用，随驱动包放在 `probe-x86\`（见[构建与装载的参考](../../loading/build-load/reference.md#打包)）。
- 十二份计算着色器由 `gen-pso-dxil.ps1` 编成 DXBC 容器，写入 `d3d12probe_pso_dxil.h`。脚本不进入构建。容器随 `d3d12probe.c` 编译进程序。`-compute` 复用这份容器，另有一份 `cs_table_struct_id`：HLSL 在 `mesa/tests/d3d12probe/hlsl/`，由同一脚本加 `-Set compute` 编成容器，写入 `d3d12probe_compute_dxil.h`。两套各写各的头文件，重新生成一套不改另一套的字节。`-hang` 的两份着色器（死循环与恢复一步的写入）同样由这个脚本加 `-Set hang` 编成容器，写入 `d3d12probe_hang_dxil.h`。`-gva` 的根 SRV/UAV 计算着色器 `hlsl/gva_root_copy.hlsl` 由 `-Set gva` 编成容器，写入 `d3d12probe_gva_dxil.h`。
- 链接 `dxgi.lib`、`d3d12.lib`、`dxcore.lib` 与 `gdi32.lib`（`D3DKMT*` 由 `gdi32.dll` 导出）。只用 Windows SDK 的头，不用 WDK 的头：`D3DKMT*` 的声明在 SDK 的 `shared\d3dkmthk.h`；SDK 的 `dxcore_interface.h` 整段包在 `#ifdef __cplusplus` 里（C 模式展开为空），`dxcore.h` 的 `DXCoreCreateAdapterFactory` 又带只有 C++ 能过的模板重载，因此 DXCore 的三个接口与工厂声明由 `d3d12probe_priv.h` 自带最小 C 定义，GUID 与虚表顺序逐字取自 SDK 头。
- `-device` 的私有内存取 `psapi.h` 的 `PROCESS_MEMORY_COUNTERS_EX.PrivateUsage`；入口 `K32GetProcessMemoryInfo` 由 `kernel32.dll` 导出，不另链 `psapi.lib`。
- x86 版与另两份编同一份源码。开发板的 `C:\Windows\SysWOW64\dxcore.dll` 存在（10.0.26100.9278），因此 x86 版照样链 `dxcore.lib`、静态导入它，不在运行期按名字取入口。
- DLL 装载通知经 `LdrRegisterDllNotification`（ntdll 的导出，SDK 头不声明，程序自带类型定义）；缺这个导出的系统上 `loaded=` 与 `unloaded=` 恒为 `-`。

## 代码位置

| 文件 | 内容 |
|---|---|
| `mesa/tests/d3d12probe/d3d12probe.c` | 全部子命令的参数解析、分派与 `main`，以及片段包含区 |
| `mesa/tests/d3d12probe/d3d12probe_priv.h` | 跨源文件原型、`extern` 全局、DXCore/LDR 最小 C 定义、`d12p_printf` 宏与 `D12P_SDK_EXPORT_TEXT` |
| `mesa/tests/d3d12probe/d3d12probe_core.c` | 各组共用的部分：`d12p_printf`、`d12p_create_device`、`d12p_devcaps`、`d12p_highest_sm`、`d12p_buffer_create`、`d12p_queue_create`、`d12p_run_group` 与句柄/线程统计 |
| `mesa/tests/d3d12probe/d3d12probe_device.c` | `-device`、`-devloop` 与 DXGI/DXCore/KMT 适配器枚举 |
| `mesa/tests/d3d12probe/d3d12probe_usage.c` | `d12p_usage` 用法说明 |
| `mesa/tests/d3d12probe/d3d12probe_mem.h` | `-mem` 的十九个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_pso.h` | `-pso` 的九个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_pso_dxil.h` | 十二份 HLSL 编成的 DXBC 容器 |
| `mesa/tests/d3d12probe/gen-pso-dxil.ps1` | 把 HLSL 编成容器并写入头文件（`-Set pso` 写上一行的头文件，`-Set compute` 写下一行的）。不进入构建 |
| `mesa/tests/d3d12probe/d3d12probe_compute_dxil.h`、`mesa/tests/d3d12probe/hlsl/cs_table_struct_id.hlsl` | 只给 `-compute` 用的着色器的容器与 HLSL |
| `mesa/tests/d3d12probe/d3d12probe_queue.h` | `-queue` 的七个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_bind.h` | `-bind` 的六个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_cmd.h` | `-cmd` 的八个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_compute.h` | `-compute` 的八个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_bgp.h` | `-bgp` 的四个子测试（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_hang.h` | `-hang` 的十六步与 `-dry`、`-remove` 的判定（随 `d3d12probe.c` 编译） |
| `mesa/tests/d3d12probe/d3d12probe_hang_dxil.h` | 死循环与恢复一步的着色器的 DXBC 容器 |
| `mesa/tests/d3d12probe/hlsl/hang_cs.hlsl`、`hlsl/hang_fill_cs.hlsl` | 上面两份着色器的 HLSL |
| `mesa/tests/d3d12probe/d3d12probe_gva.h` | `-gva` 的两个子测试（随 `d3d12probe.c` 编译；文档归 [GPU 地址](../../memory/gpu-va/README.md)） |
| `mesa/tests/d3d12probe/d3d12probe_gva_dxil.h`、`mesa/tests/d3d12probe/hlsl/gva_root_copy.hlsl` | `gva_high` 的根 SRV/UAV 计算着色器的容器与 HLSL |
| `mesa/tests/build-tests.ps1` | 构建登记 |

## 依赖

<!-- docs-tree:deps:begin -->
依赖：无
所属中模块依赖：[加载与设备](../../loading/README.md)（`D12-LOAD`）
被依赖：无
<!-- docs-tree:deps:end -->

## 本目录的文件

- [reference.md](reference.md)：`-caps`、`-device`、`-devloop`、`-mem` 与 `-hang` 的命令行与输出行。`-pso`、`-queue`、`-bind`、`-cmd`、`-compute` 与 `-bgp` 的步骤、判定与 `D12P-PSO`、`D12P-QUE`、`D12P-BIND`、`D12P-CMD`、`D12P-CMP`、`D12P-BGP` 行见本文。
- [testing.md](testing.md)：电脑上的自测、开发板上的判据与验证记录。
