# 描述符拷贝的参考

上级：[描述符拷贝](README.md)。配对与跳过规则见 [design.md](design.md)。

## 设备核心表项

descriptors 区在 `d3d12_descriptor_area.c` 里装上下面两项。原型是 `_0003` [SDK: um/d3d12umddi.h:1900-1915]。

| 表项（`D3D12DDI_DEVICE_FUNCS_CORE_0109`） | 行为 |
|---|---|
| `pfnCopyDescriptors` | 按区间复制。区间大小指针为空时，每个区间是 1 个。没有返回值 |
| `pfnCopyDescriptorsSimple` | 复制一段连续描述符。个数为 0 时不读句柄。没有返回值 |

两个入口都不调用 `pfnSetErrorCb`。参数不合法时写入原因，目的记录保持原样，或者仅跳过当前这一对。

`_In_` 的起点指针在区间个数大于 0 时不得为空。区间大小指针是 `_In_reads_opt_`，为空表示每个区间 1 个。

## 日志行

拒绝是关键行。详细行仅在 `RK_D3D12_VERBOSE` 为 `1` 时写出。同一原因仅写第一次，之后计数。

| 触发 | 日志行 |
|---|---|
| 详细开关下的每次调用 | `pfnCopyDescriptors: copied <n> descriptors, type <名>, ranges <a>/<b>, source crc 0x<8 位>, dest crc 0x<8 位>` |
| 简单入口的同一行 | `pfnCopyDescriptorsSimple:` 开头，其余字段与上一行相同 |
| 类型不是 0～3 | `DescriptorHeapsType <值> is not 0, 1, 2 or 3, copy 0` |
| 起点指针为空 | `pDestDescriptorRangeStarts is NULL` 或 `pSrcDescriptorRangeStarts is NULL`，并写出区间个数 |
| 句柄不属于任何堆 | `descriptor handle 0x<值> does not belong to a heap`，并写出区间序号与 `DescriptorHeapsType` |
| 类型不符 | `descriptor heap <地址> type <名> does not match DescriptorHeapsType <名>` |
| 越过堆末尾 | `descriptor heap <地址> index <下标> size <个数> extends past count <堆的个数>` |
| 合计不等 | `dest descriptor count <n> does not equal source descriptor count <n>, copy <较小的 n>` |

跳过当前这一对时，行末是 `the rest of this range pair is skipped`。

`<a>/<b>` 是目的区间个数与源区间个数。简单入口两边都是 1。`<名>` 是 `CBV_SRV_UAV`、`SAMPLER`、`RTV`、`DSV`。类型不是 0～3 时，详细行里的类型名是 `UNKNOWN`。

CRC32 覆盖这次实际写入的 0～55 字节，按复制顺序拼接。源侧使用 CPU 记录，不使用 GPU 内存。
