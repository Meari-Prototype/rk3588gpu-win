# CPU 映射与缓存属性的测试

本文件写映射与解除映射在电脑上的单测与上板时要核对的项。行为见 [design.md](design.md)，日志行见 [reference.md](reference.md)。

## 电脑上的检查

| 检查 | 命令 | 通过的条件 |
|---|---|---|
| 单测与 x64 驱动 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch x64 -Test -Src <mesa 工作树> -BuildDir <构建目录>` | `meson-logs\testlog.txt` 全部通过；`d3d12` 套件里的 `D12-MEM-HEAP (object)` 一行 `OK`；运行前、运行后的 `%TEMP%\MEM????.tmp` 个数相同 |
| ARM64 实体 | `pwsh -NoProfile -File mesa\build.ps1 -D3d12 -Arch arm64 -Src <mesa 工作树> -BuildDir <构建目录>` | 退出码 0；新建与改动的文件 0 警告；`rk3588gpu_umd12.dll` 只导出 `OpenAdapter12` |

单测在 `tests/d3d12_heap_test.c` 里，与堆对象的用例同一个程序。用例经 `d3d12_ddi_area_memory` 装好 memory 一区的五个入口，用假后端与假运行时的核心层回调建出一个设备，再建拆堆。假后端的 `memory_map` 每次交回同一个哨兵指针，并在调用记录里留下内存对象；用例据此核对重复映射没有第二次调用后端。

## 单测的用例

| 分组 | 覆盖的内容 |
|---|---|
| 按区填表 | memory 一区的五个入口非空：建删三个与映射两个 |
| 映射与解除 | 第一次映射调一次后端并交回非空指针；同一个堆再映射一次交回同一个指针，调用记录仍只有一条 `memory:map`；解除一次不调后端，第二次解除调 `memory:unmap` 且解除的是同一个内存对象；第三次解除只写一行、不调后端 |
| 未映射的解除 | 从没映射过的堆解除映射，后端调用条数不变；再解除一次仍不变，说明行只出现一次 |
| CPU 不可见 | 默认堆（`L1`、`NOT_AVAILABLE`、用途位 `BUFFERS`）映射回 `E_INVALIDARG`，写出 `CPUPageProperty=0` 与原因；后端调用只有建堆时的导入 |
| `WRITE_BACK` | 同一个写回堆反复映射、解除，再换一个写回堆映射：写合并说明在日志里只出现一次，且写明写正确、读慢、内核驱动没有缓存映射 |
| 空参数 | 映射的私有内存为空、输出指针为空、设备为空各回 `E_INVALIDARG` 并写出原因；解除映射的设备为空、私有内存为空各写一行，不调后端 |
| 拆掉之后 | 堆拆掉之后再映射回 `E_INVALIDARG`，写出堆没有建出，不调后端 |

## 真实输入

- 堆描述取开发板建设备路径上的默认堆：`ByteSize=65536`、`MemoryPool=L1`、`CPUPageProperty=NOT_AVAILABLE`、`Flags=BUFFERS`、两个节点掩码为 1；另取 `WRITE_COMBINE` 与 `WRITE_BACK` 各一个。
- 分配句柄与地址堆起点取开发板实测的 `0x40000740` 与 `0x102000000`，运行时堆资源句柄取相邻值 `0x40000741`（[堆](../heaps/testing.md)的"堆对象的单测的用例"）。
- 枚举按"未定、未指定"取值输入：`D3D12DDI_CPU_PAGE_PROPERTY_NOT_AVAILABLE`、`WRITE_COMBINE`、`WRITE_BACK` 各取一次。

## 开发板上的检查

设备建成之后，映射入口在开发板上可用：`d3d12probe -mem` 的映射与读回子测试在设备建成后运行，判据见[测试与回归](../../testing/README.md)。建设备失败时运行时停在函数表的桩上（[设备创建与销毁](../../loading/device/README.md)），映射入口不被调用，上板只核对建设备路径不受本模块影响。
