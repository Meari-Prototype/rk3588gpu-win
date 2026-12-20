# DXIL 译成 SPIR-V 的测试

上级：[DXIL 转 NIR](README.md)。

单测名 `D12-DXIL-NIR`，可执行文件 `d3d12_shader_dxil_test`，套件 `d3d12`。它随 D3D12 档的全部单测一起运行：

```
pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src mesa\src\mesa-26.0.8 -BuildDir mesa\build\d12-dxil-x64
```

通过时，该用例的输出含：

```
cs_empty-board-rs: entry=main workgroup=1x1x1 spirv=<字节数>
cs_entry_cs: entry=cs workgroup=1x1x1 spirv=<字节数>
cs_empty: entry=main workgroup=1x1x1 spirv=<字节数>
cs_root_uav_raw: entry=main workgroup=1x1x1 spirv=<字节数>
...
d3d12_shader_dxil_test: PASS (0 checks failed)
```

被测函数是 `d3d12_shader_dxil_translate`。程序字节先经 `d3d12_dxil_program_read`。入口类型为 5。

SPIR-V 的前 4 字节须为 `0x07230203`。字节数不小于 20，并且是 4 的倍数。

## 输入

| 用例 | 输入 | 核对 |
|---|---|---|
| cs_empty 配开发板参数 | 语料里的空函数（888 字节），哈希取开发板实测的 16 字节，从 `0x29` 到 `0xf0`。根签名为开发板实测的空签名：1.2 版、0 个参数、0 个静态采样器、`Flags=0`、`NodeMask=1` | 成功。入口 `main`，工作组 1×1×1 |
| cs_entry_cs 配开发板参数 | 语料里入口函数名为 `cs` 的空函数（884 字节，与 cs_empty 同形），哈希与根签名同上一行 | 成功。翻译报告的入口名是 DXIL 一侧的 `cs`；SPIR-V 里计算阶段的 `OpEntryPoint` 名字是 `main`（`D3D12_SHADER_DXIL_SPIRV_ENTRY_POINT`），不是 `cs`；工作组 1×1×1 |
| cs_empty | 语料里的空函数。根签名用上一行的空签名，另一次传入空指针 | 两次都成功。入口 `main`，工作组 1×1×1。两份 SPIR-V 逐字相同 |
| cs_root_uav_raw | 根 UAV `u0`（类型 UAV、寄存器 0、空间 0、可见性 `ALL`、描述符标志 `NONE`） | 成功。入口 `main`，工作组 1×1×1 |
| cs_root_cbv | 根 CBV `b0` 加根 UAV `u0` | 成功 |
| cs_root_constants | 根常量 `b0` 4 个字加根 UAV `u0` | 成功 |
| cs_table_structured | 一张表两个范围：结构化 SRV `t0` 4 个、原始 UAV `u0` 4 个 | 成功 |
| cs_table_raw、cs_table_typed | 一张表：UAV `u0` 4 个 | 成功 |
| cs_table_unbounded | 一张表两个范围：UAV `u0` 4 个、space1 的无界 SRV `t0`（`NumDescriptors` 取 `0xFFFFFFFF`） | 成功 |
| 不覆盖的根签名 | cs_root_uav_raw 配上开发板实测的空签名 | 失败，没有 SPIR-V。`reason` 与日志含 `class=UAV`、`kind=11 (RAW_BUFFER)`、`space=0, register=0`、程序的哈希 |
| 四个回调（接受） | 表里的结构化 SRV；根 UAV `u0`；表里的类型化 UAV 与带计数器的结构化 UAV；根常量 `b0` 4 个字（前面排一个根 UAV）；根 CBV `b0` | 返回接受，绑定分别是：堆（`set=0`、`binding=0`、`use_heap`、堆内偏移 0、SSBO）、缓冲设备地址（序号 0）、texel 缓冲与带计数器标志、推常量的第 0 个字（已扣除根描述符段）、缓冲设备地址（序号 0） |
| 四个回调（拒绝） | 采样器 `space=1`、`register=2`；纹理 UAV；`class_id=9` | 采样器与纹理返回拒绝，日志含类别、种类、空间与寄存器；同一四元组再调用一次只写一行；`class_id=9` 返回 -1，日志写 `class_id=9` |
| 位码多一个尾字节 | cs_empty 的位码复制后在末尾加一个 0。魔数与顶层块仍在 | 失败。日志阶段为 `parse`，哈希为开发板实测的 32 位十六进制。翻译库对魔数之后被改乱的位码会在解码器里断言退出，因此不用那种输入 |
| 空程序 | 程序指针为空 | 失败。原因含 `program=NULL` |
| 已拒绝的程序 | `pShaderCode` 为空的读取结果 | 失败。原因含 `already rejected`。不调用翻译库 |
| 落盘开 | `RK_D3D12_DUMP_SHADERS=1`，翻译 cs_empty | `.dxil` 为 888 字节，与程序逐字相同。`.spv` 与结果里的 SPIR-V 逐字相同 |
| 落盘失败 | 同一开关，cs_root_uav_raw 的根签名传空指针（没有根参数覆盖） | `.dxil` 与程序逐字相同。不创建 `.spv`。日志含 `SPIR-V not written` |
| 落盘关 | 变量取 `0`、`11`、`true`、`1 `（末尾有空格）或删除该变量 | 不写 `.dxil`。日志没有 `DXIL program written` |
| 两个线程 | 各把 cs_root_uav_raw 翻译 50 次，共用一个根 UAV `u0` 的根签名 | 100 次都成功。两线程的 SPIR-V 逐字相同。入口都是 `main`，工作组 1×1×1 |

根签名都用 C 结构建（`d3d12_root_signature_create`）；表内范围的起点取 `0xFFFFFFFF`（紧随前一个范围），无界范围排在表内最后。

语料里没有采样器。采样器回调由“四个回调（拒绝）”一行直接调用，种类为 14。

落盘目录由单测在仓库临时目录下创建，名字是 `dump`。用例结束时删除写出的文件。

## 术语

| 术语 | 含义 |
|---|---|
| 空根签名 | 1.2 版、0 个参数、0 个静态采样器。开发板实测的 `Flags` 为 0，`NodeMask` 为 1 |
