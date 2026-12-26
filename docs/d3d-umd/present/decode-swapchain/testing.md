# 解码交换链的测试

本文件写解码交换链的单测、开发板判据与判据汇总。行为与日志行见 [README.md](README.md)。

## 单元测试

mesa 构建目标 `d3d10umd_umd_policy_test` 覆盖子资源判定 `PresentSubresourceOkFor`，含开发板实测的输入（合成路线、4 层 NV12、子资源号 1），通过时末行 `UmdPolicy_test: all passed (<n> checks)`。

## 开发板判据

探针是 `d3d11probe -dswap`：在主显示器正中开一个 960×540 的无边框窗口，在 4 层 NV12 解码纹理数组上建解码交换链，每 500 ms 交下一层，层号 0、1、2、3 循环。

```
d3d11probe -dswap -seconds 12
```

判据：

1. 探针 `TEST dswap PASS`，`dswap present total=<N> failed=0`，逐帧行里有层号不为 0、`hr=0x00000000` 的交帧。
2. 探针进程的用户态驱动日志（`C:\rock5t\tmp\d3d10umd-<进程号>.log`）至少有一行 `PresentCb(comp): decode swap chain slice <k> of 4 presented as the whole allocation`，`k` 不为 0。
3. 同一份日志没有 `PresentCb(comp) skipped`。
4. 内核日志没有 E 级行、页错误与超时恢复。

- 回调的回答（`PresentCb(comp) ok` 或 `FAILED`）、合成状态与各层方块的坐标只记录。
- 合成进程取到哪一层（dwm 日志里视频处理器输入视图的起始层）不在切片里判：dwm 的日志与探针的进程号对不上，要人工对照 README 的“日志”一节。
- 画面：深灰底（约 26,26,31）加一个 48×48 的青绿方块，方块的位置每 500 ms 跳一次，底色不变，不闪烁。

## 判据汇总

本表列出本模块的源码范围与验证项：`源码` 行标明覆盖的代码路径，`切片` 项在开发板上经 `pwsh -NoProfile -File tools\ci\board-run.ps1 -Run -Module D3D-PRES-DSWAP[:<切片名>]` 运行（用法见[开发板测试 › 单独运行判据](../../../testing/board/README.md#单独运行判据)）。`DxgiFns.cpp` 是几个呈现模块共用的文件，只列本模块的判定所在的 `UmdPolicy.h` 与交帧所在的 `DxgiFns.cpp`。

| 项 | 类 | 内容 | 通过 |
|---|---|---|---|
| `code` | 源码 | `mesa:src/gallium/frontends/d3d10umd/DxgiFns.cpp`、`mesa:src/gallium/frontends/d3d10umd/common/UmdPolicy.h` | — |
| `slices` | 切片 | `D3D-PRES-DSWAP:slices` | — |
