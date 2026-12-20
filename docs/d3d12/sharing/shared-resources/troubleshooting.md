# 共享堆与资源的排障

本文件写共享堆与资源打开时的故障：现象、原因与处理。打开的判定与路线见 [design.md](design.md)，日志行原文见 [reference.md](reference.md)。

| 现象 | 原因 | 处理 |
|---|---|---|
| D3D12 以 `OpenSharedHandle(ID3D12Resource)` 打开 Vulkan 导出的多 mip 或多层纹理，回 `0x8007000e`；同一纹理在 D3D11 一侧打开正常。PanVK 的错误日志有 `panvk_d3d12: image create rejected: layout mask 0x8, … a displayable image has 1 mip level` 或 `… a displayable image has 1 array layer`，D3D12 用户态驱动日志有 `opened texture rejected: … image_create=…` | 打开方把布局类别为 AFBC 的描述块一律按可显示 AFBC 掩码（层掩码 0x8）建图像。可显示 AFBC 只收单 mip、单层的表面，PanVK 拒绝多 mip 与多层的描述 | 打开方按 `d3d12_shared_afbc_displayable` 区分两条路线：不满足可显示条件的 AFBC 描述块按显式修饰符路线建，修饰符取描述块记下的值，级数与层数取资源描述。打开纹理的拒绝行写出 `route=`、`modifier=`、`mips=`、`layers=` 与后端的 32 位 HRESULT；路线是 `AFBC explicit modifier` 的打开不经可显示掩码，PanVK 一侧没有 `a displayable image has …` 行。仍被拒时按拒绝行的字段与原因查 |
| 打开 D3D12 之间共享的深度模板纹理回 `0x8007000e`，打开纹理的拒绝行是 `… route=D3D12 rebuild …: modifier=…`、`plane_count=…` 或 `image_size=…`（原因 `the built image has modifier 0x…, %u planes, %llu bytes; the shared description records modifier 0x…, %u planes, %llu bytes`） | 打开方按创建方记下的资源描述与堆的 CPU 可见性重建图像，建成后的修饰符、平面数与整幅大小与描述块逐值不等。两侧装载的驱动不是同一版本（例如创建方是旧包），或创建方的建图参数被改过，都会让同一组参数得到不同的布局 | 核对两侧的驱动包版本一致；再看两边的日志：创建方的建成行与打开行都写出 `modifier`、平面数与 `size`，逐项相同才是等价资源。布局不同时不能按记下的描述读写，这一份分配只能由与创建方同版本的驱动打开 |
