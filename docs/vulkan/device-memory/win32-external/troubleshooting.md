# Win32 外部内存与同步的排障

本文件按现象列本模块的已知故障：原因与处理。规则与依据见 [design.md](design.md) 与 [platform.md](platform.md)。

| 现象 | 原因 | 处理 |
|---|---|---|
| D3D12 按 `ID3D12Resource` 打开 Vulkan 导出的纹理成功、`GetDesc … match=1`，随后 `GetCopyableFootprints` 的总数为 `UINT64_MAX`（探针写 `footprints invalid total=0xffffffffffffffff`）；按这个总数建缓冲时 D3D12 用户态驱动写 `pfnCheckResourceAllocationInfo: buffer desc rejected: Width=18446744073709551615` 与 `pfnCreateHeapAndResource: heap desc rejected: ByteSize=18446744073709551615`，回 `E_OUTOFMEMORY` | 运行时私有数据资源块的 `Alignment` 与描述的其余字段不相容，运行时把整个描述当作无效。已查明的一类：写了 4096，但第 0 级在一层上的字节数超过 64 KiB（例如 256x256 `R8G8B8A8_UNORM`，第 0 级 256 KiB），文档只允许第 0 级不超过 64 KiB 的纹理取 4 KiB 对齐 | 看探针的 `desc …` 一行：`align=4096` 时按 [资源块的对齐](design.md#资源块的对齐) 的四条核对描述块（采样数、布局、渲染目标与深度模板标志、第 0 级字节数），不合时是 `pan_wddm_rt_priv_small_texture` 的判定有误。可在电脑上用 WARP 对同一份描述调 `GetCopyableFootprints` 复现，结论与适配器无关（[testing.md](testing.md#电脑上的核实资源块的对齐)） |
| 共享资源的另一个持有方（例如 D3D11 进程）取得键控互斥之后没有释放就退出，此后带这把键控互斥的 `vkQueueSubmit` 每次都回 `VK_ERROR_UNKNOWN`；PanVK 写 `keyed mutex was abandoned by its previous owner and is no longer consistent`，kmod 写 `D3DKMTAcquireKeyedMutex2 (… nt=0x00000080 …): keyed mutex abandoned by its previous owner; not acquired` | 系统在持有方遗弃之后不再保证互斥：此后每一次取得都回 `STATUS_ABANDONED`，交回的 `FenceValue` 不是同步对象的当前值，另一个句柄也能同时取得。驱动照 D3D11 运行时的做法按没有取得处理，不等待、不发信号、不释放 | 应用重建共享资源与键控互斥（DXGI 文档对 `AcquireSync` 回 `WAIT_ABANDONED` 的要求相同，见 [platform.md](platform.md#取得与释放的返回状态)）；设备没有丢失，不带这把键控互斥的提交仍然正常 |
