# D3D12 视频探针的排障

本文件写视频组输出异常时的现象、原因与处理。判据的道理见 [design.md](design.md)，输出各行的格式见 [reference.md](reference.md)。

| 现象 | 原因 | 处理 |
|---|---|---|
| `vcaps_decode` 的明细行 `unplanned count=1 pairs=`（名单为空或只有一个不可见字符），同一次输出里计划的二十一行全部 `reported=1`，本驱动上判 `FAIL a<n> driver_value unplanned=1 want=0` | 探针的记数出错，不是驱动的回答：记号数组 `reported` 的长度小于计划的行数（16 个元素对二十一行）时，驱动报出计划的第 17～21 行，标记越界写到其后的计划外计数与名单上（第 17 行的标记把计数写成 1，第 18 行的标记在名单首字节写入 `0x01`）。电脑上的别家显卡不报这几行，不复现 | 记号数组的长度取计划的行数（`D12V_DECODE_PLAN_N`），`-vpure` 的 `vpure_vcaps_seen` 按开发板实测的二十一对核对。以后再见计划外的计数与 `unplanned profile=<名字或 GUID> format=<格式号>` 的行数不等时，同样先查探针的记数 |
| 关了 `VideoEnable` 的配置（H.264 解码不可用）下，`vcaps_decode` 判 `FAIL a<n> driver_value DECODE_HISTOGRAM profile=H264 components=0x0/0/0 want=0x7/256/32`，明细行 `DECODE_HISTOGRAM ... hr=0x00000000 components=0x0 bins=0 bits=0` 与 `DECODE_CONVERSION_SUPPORT ... NV12->NV12 ... support=0x0` | 探针的期待写错，不是驱动的回答：驱动对没有报出的 profile 回答"不支持"（`S_OK`、出参全 0），探针却不看 H.264 是否可用，一律期待支持 | 后处理两项的期待跟随 H.264 解码是否可用（明细行 `DECODE_POST profile=H264 available=<0/1> ...`，规则见 [design.md](design.md) 的 `vcaps_decode` 一节）。`available=0` 时只要求直方图分量为 0、转换不含 `SUPPORTED` |
