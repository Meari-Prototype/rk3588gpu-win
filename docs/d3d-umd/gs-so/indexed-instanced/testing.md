# 带索引、实例化与 DrawAuto 的测试

本文件写探针覆盖的内容与开发板验证记录。排障见 [troubleshooting.md](troubleshooting.md)。

## 单元测试

输入装配的上界（拓扑、派发数、展开缓冲的字节数）由 `pan_sidefx_test`（`src/gallium/drivers/panfrost/pan_sidefx_test.c` 的 `test_input_assembly`）逐拓扑核：不带索引、带索引不认重启、带 16 位与 32 位索引认重启（D3D 的写法）三种输入，另加凑不出图元与超过 32 位两个边界。顶点着色器软件变体的编译由离线编译测试覆盖：`d3d10umd_shader_test --vs-sw`（`src/gallium/frontends/d3d10umd/d3d11/ShaderTGSI_test.c`）把 35 个用例的软件变体全部编过。

## 开发板测试

`mesa/tests/d3d11probe/d3d11probe.c` 的 `-gs` 组。每项画在 64×64 渲染目标上，读回按矩形区域逐像素核对。

| 项 | 判据 |
|---|---|
| `gs_indexed` | 16 位索引，起始索引 2、基准顶点 -1。顶点缓冲 6、7 行是蓝色诱饵，忽略任一项就取错 |
| `gs_indexed_strip16` / `gs_indexed_strip32` | 带切断索引的三角形带，两个四边形都填满，中间与四周为空。光栅状态剔背面，切断后奇偶不重数时测试会失败 |
| `gs_instanced` | `DrawInstanced(6, 2, 0, 1)`，每实例属性按起点平移，图元号每个实例从 0 数 |
| `gs_indexed_instanced` | `DrawIndexedInstanced(24, 2, 0, 0, 0)` 配输出数量不定的动态拓扑，判据同 `gs_cull` |
| `gs_drawauto` | 先用流输出写 6 个顶点，再以该缓冲为 0 号顶点缓冲调用 `DrawAuto`，画出整幅 |
| `gs_big` | 一帧 32 次大绘制，累计超过每批 heap，中途必须换批次；32 条标记逐条核对 |

电脑上的判据灵敏度核对：每次只改一处判据、重新编译、在 WARP 上运行，7 处改动全部让对应项失败，其余项仍通过。诱饵行、起始实例号、切断值、`DrawAuto` 偏移与"模拟丢弃一次绘制"各覆盖一处。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-10-20 | 0.0.1020.54 | `-gs` 15/18：`gs_instanced` 读回 0，其余新增项通过 |
| 2026-10-20 | 0.0.1020.1102 | `-gs` 16/18：有索引、实例化与 `DrawAuto` 全部通过；余下两项是邻接与流输出的跳过 |
| 2026-10-20 | 0.0.1020.1102 | 每实例属性加上起始实例号后 `gs_instanced` 通过 |
| 2026-10-22 | 0.0.1022.137 | `-gs` 21/21：新增项与大绘制全部通过，`fault 0` |
