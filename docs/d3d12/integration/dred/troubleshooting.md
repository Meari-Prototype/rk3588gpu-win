# DRED 的故障排查

上级：[DRED 与页错误信息](README.md)。本文件按"现象 → 原因 → 怎么查 → 处理"记录自动面包屑读不出期望结果的情况。探针的取数方式见 [design.md](design.md) 的"探针怎样核对'最后完成的一项'"，开发板上的判据见 [testing.md](testing.md)。

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| 设备确实移除（`removed_reason` 为 `0x887a0005`～`0x887a0007`）之后，`breadcrumbs` 一行为 `hr=0x00000000 nodes=<1 或更多> found=0 count=0 last=0 op=-1` | 运行时交出了节点，但没有一个节点的名字等于 `d12p_hang_list`。`count=0 last=0 op=-1` 是没有找到节点时的缺省值，不是从节点读出的；`BreadcrumbCount` 由运行时在录制时记下，不由 GPU 写，因此这一现象不能由"GPU 的写入丢失"解释。节点可能是这张列表而名字落在探针没有比较的一侧，也可能是别的命令列表 | 读 `breadcrumbs` 一行之前的 `D12P-HANG a<n> node=<序号> …` 节点行：（1）`list_a`、`list_w` 哪一个是 `d12p_hang_list`，`match` 是否为 1；（2）`history` 是否含探针录制的拷贝（7，`COPYBUFFERREGION`）、屏障（15，`RESOURCEBARRIER`）与派发（6，`DISPATCH`）；（3）`count` 与 `last`。详细档驱动日志里，这张列表录制期间应有运行时插入的 `pfnWriteBufferImmediate: command list … mode=2 written` 行 | 名字只在 W 一侧：探针已同时比较 A 与 W，节点行 `match=1`、汇总行 `found=1`。名字为空或是别的列表、而 `history` 与探针的列表不符：差别在运行时对本驱动的处理或用户态驱动（例如运行时据能力回答决定为哪类命令列表记面包屑），记下节点行与同一时刻的用户态驱动日志，查用户态驱动的命令列表创建与 `pfnWriteBufferImmediate` 入口。找到节点而 `last` 为 0 或小于期望：才涉及 GPU 写入可见性，查已有堆在 GPU 页表里的属性与复位路径在复位前是否清了 GPU 缓存 |
| `-hang -dry -remove` 在 WARP 上 `breadcrumbs` 为 `PASS … hr=0x00000000 nodes=0 found=0` | 运行时只为检测到移除时仍未完成的 GPU 工作串节点（`ns-d3d12-d3d12_auto_breadcrumb_node.md` 第 50 行）；`-remove` 在列表执行完之后才移除设备，没有未完成的工作 | 无须查；这是 WARP 上的已知读数 | 不处理。按名字匹配这一步只能在开发板上整卡复位的 `-hang` 里核对 |
