# 内存对象互通的排障

本文件列出内存对象互通的已知故障：现象、原因与处理。行为见 [design.md](design.md)，测试见 [testing.md](testing.md)。

| 现象 | 原因 | 处理 |
|---|---|---|
| `PANVK_DEBUG=trace`（或 `dump`、`sync`）下运行 D3D12 程序，第一次提交后输出 `Access to unknown memory <地址> in .../src/panfrost/genxml/decode.c:<行>`，随后 `Assertion failed: 0, file .../src/panfrost/genxml/decode.h`，进程以 `-1073740791` 结束。地址是 D3D12 堆（例如着色器可见描述符堆的内嵌堆）的 GPU 地址，可在 UMD 日志 `pfnCreateHeapAndResource: heap ... created: ... GPU address=0x<地址>` 中找到。 | 解码器只认登记过的 GPU 地址。D3D12 前端的堆导入与打开经 `panvk_d3d12_memory_object_create` 建映射，不经 `panvk_AllocateMemory`，没有向解码器登记。 | 本模块在建好映射之后登记、释放时由 `panvk_FreeMemory` 解除（[design.md](design.md) 的"追踪与转储模式下的解码器登记"）。仍出现时：地址落在 4 GiB 及以上的分配里（日志有 `is not registered with the trace decoder`），或来自没有登记的另一条映射路径（例如平铺资源的映射）。不改解码器遇到未知地址时断言退出的行为：未知地址说明登记有缺口，继续解码只会写出错误的内容。 |
