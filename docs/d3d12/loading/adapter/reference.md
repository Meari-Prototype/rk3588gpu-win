# 适配器入口的参考

上级：[适配器入口](README.md)。流程见 [design.md](design.md)。

## 接口

| 接口 | 调用方 | 参数与返回值 | 说明 |
|---|---|---|---|
| `OpenAdapter12` | D3D12 运行时，经 D3D12 垫片 | 入：`D3D12DDIARG_OPENADAPTER *`。返回 `S_OK`；参数为空时 `E_INVALIDARG`；被开关或名单拒绝时 `E_FAIL`；分配失败时 `E_OUTOFMEMORY` | 唯一的导出 [SDK: um/d3d12umddi.h:2686-2694]。最后一步注册分配日志的 provider |
| `pfnCloseAdapter` | D3D12 运行时 | 入：适配器句柄。返回 `S_OK`；句柄为空时 `E_INVALIDARG` | 写关闭行（含进程内存活的设备数与持有本适配器的设备数），放掉运行时的引用；最后一个引用放掉时（进程里没有存活设备则先写计数汇总）注销 provider 并释放适配器对象 |
| `d3d12_adapter_rt_tier`（`d3d12_adapter.h`） | 光追状态对象的校验与建立输入的转储（`d3d12_rt_state_object.c`） | 无入参。返回 0 或 11（取值同 `D3D12DDI_RAYTRACING_TIER`：不支持或层级 1.1）；本进程没有打开过适配器时返回 0 | 最近一次 `OpenAdapter12` 按能力回答 1006 的 `RaytracingTier` 的同一判定计算得到的层级，按进程记一份，见 [design.md](design.md#按进程记的光追层级) |
| `d3d12_adapter_batched_markers`（`d3d12_adapter.h`） | 命令列表建历史缓冲的判定（带 `ENABLE_MARKERS` 的列表） | 入：适配器指针。返回本适配器是否打开标记；适配器为空时返回 `false` | 取能力回答快照里的标记开关与内核 VERSION 载荷的能力位，按 `d3d12_caps_batched_markers`（`d3d12_caps_rules.h`）判定；与能力 1071 的回答用同一份结论 |

## 日志行

| 日志行（原文） | 含义 | 出现条件 |
|---|---|---|
| `open adapter: <pOpenData\|pOpenData->pAdapterCallbacks\|pOpenData->pAdapterFuncs> is NULL, return E_INVALIDARG (0x80070057)` | `OpenAdapter12` 的参数为空 | 每种原因只写第一次 |
| `OpenAdapter12: kmd private info unusable: hr=0x<8 位十六进制> magic=0x<8 位> payload=<字节数> (want 0x514B4752, 152 or 168)` | 私有信息读取失败或不符（回调失败、魔数不对、载荷长度不是 152 或 168 三种原因） | 每种原因只写第一次 |
| `OpenAdapter12: kmd private info has no hardware facts: payload=152 (the kernel driver answers only struct rkgpu_version, want 168), caps use no GPU id and no shader core mask` | GPU 内核驱动是只认 152 字节载荷的旧版本，应答里没有 GPU 号与核掩码 | 只写第一次 |
| `OpenAdapter12: kmd private info has no hardware facts: payload=168 flags=0x<8 位> (RKGPU_ADAPTER_HW_F_VALID 0x1 is clear: the device has not started), caps use no GPU id and no shader core mask` | 应答带硬件事实的位置，但内核尚未读到硬件 | 只写第一次 |
| `OpenAdapter12: out of memory for the adapter object (<字节数> bytes)` | 适配器对象分配失败 | 每种原因只写第一次 |
| `OpenAdapter12: adapter <地址> opened, hRTAdapter=<值>, kmd qai hr=0x<8 位> magic=0x<8 位> payload=<字节数>, kmd "<name>" "<driver_version>", gpu_id=0x<8 位> cores=0x<十六进制> valid=<0\|1>, caps level=<等级> source=<来源> compute_only=<0\|1> shader_asm=<0\|1> rt=<值> markers=<写法>` | 适配器已打开，附私有信息的结果、GPU 内核驱动报的名称与版本串、硬件事实（GPU 号、着色核掩码与是否有效）、能力回答的最终等级与上限来源（`default`、环境变量原文或关闭文件的固定写法）、两个实验开关（等级与只计算）与反汇编开关的生效值、1006 回答的光线追踪层级（`rt=` 为 11 或 0）、标记的合成判定（`markers=1`；开关关闭时 `markers=0 (env RK_D3D12_MARKERS=0)`；开关打开而内核能力位没有历史缓冲时 `markers=0 (kernel caps 0x<十六进制> without history buffer)`） | 每次打开 |
| `OpenAdapter12: allocation logging provider Microsoft-Windows-D3DUmdLogging registered (register count <数>)` | 本进程第一次注册分配日志的 provider | 每进程一次 |
| `adapter <地址>: allocation logging provider Microsoft-Windows-D3DUmdLogging unregistered (register count <数>)` | 最后一个适配器对象释放时注销 provider | 详细开关打开时，每个适配器对象一次 |
| `pfnGetCaps: invalid argument: hAdapter is NULL, return E_INVALIDARG (0x80070057)` | `pfnGetCaps` 的适配器句柄为空（转交能力回答之前） | 只写第一次 |
| `pfnFillDDITable: invalid argument: hAdapter is NULL, return E_INVALIDARG (0x80070057)` | `pfnFillDDITable` 的适配器句柄为空（转交函数表之前） | 只写第一次 |
| `CloseAdapter: invalid argument: hAdapter is NULL, return E_INVALIDARG (0x80070057)` | `CloseAdapter` 的适配器句柄为空 | 只写第一次 |
| `CloseAdapter: adapter <地址> closed, live=<存活设备数>, device references=<设备引用数>` | 适配器已关闭，附进程内存活的设备数与关闭前持有本适配器的设备数 | 每次 |
| `<CloseAdapter\|pfnDestroyDevice>: adapter <地址> released (last reference)` | 最后一个引用放掉，适配器对象已释放；入口名是放掉最后一个引用的函数 | 每个适配器对象一次 |

- 放行与拒绝的行由开关与放行模块写，见[开关与放行的参考](../policy/reference.md)。
- 能力回答的行由能力回答模块写，见[能力回答的参考](../caps/reference.md)。
- 填表的行由函数表与未实现项模块写，见[函数表与未实现项的参考](../ddi-tables/reference.md)。
- 设备创建与销毁的行由设备创建与销毁模块写，见[设备创建与销毁的参考](../device/reference.md)。
- 计数汇总的行由日志模块写，见[日志的参考](../logging/reference.md)。适配器放掉最后一个引用、且进程里没有存活设备时写，排在释放行之前；行首一律是 `summary CloseAdapter:`（汇总的名字），放最后一个引用的可能是 `CloseAdapter`，也可能是 `pfnDestroyDevice`。
