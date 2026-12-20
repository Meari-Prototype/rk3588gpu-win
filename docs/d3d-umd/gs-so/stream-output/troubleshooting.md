# 流输出的排障

本文件写流输出缓冲没写、读到旧数据、`DrawAuto` 数量不对时的检查方法。

先运行探针 `d3d11probe -so`，看 `so_*` 行与 D3D 用户态驱动日志里的 `stream output` 行，再看流输出缓冲的内容。

## 现象与处理

| 现象（原文） | 原因 | 检查方法 | 处理 |
|---|---|---|---|
| `gs_so_vs` 的流输出缓冲一个字节都没变，日志里没有 `stream output NOT written`，同一次绘制前面清过屏 | 清屏经过 blitter。blitter 收尾时按"存了 0 个目标"恢复，等于解绑流输出目标 | 日志里 `stream output via XFB compute dispatch` 一次都不出现 | blitter 画之前存下当前目标，画完按原偏移接着写。代码在 `pan_blit.c` |
| `so_draw_now`、`so_draw_frames` 读回旧数据 | 流输出程序派发后不等。同一批次后面把它当顶点缓冲读，读到派发前的值 | 同一帧里先流输出、紧接着用这块缓冲绘制，结果与上一帧相同 | 派发后记 `xfb_unsynced`，下一个作业之前等槽 2 并失效缓存。代码在 `pan_csf.c` 的 `csf_xfb_barrier` |
| 有索引或条带的绘制仍整次不写，日志原因串是 `the index buffer is written by a pending batch` 或 `the index buffer could not be mapped` | 本批次自己写过这个索引缓冲。映射会提交本批次，而这次的派发参数还没有建出来 | 日志的原因串；同一帧里是否先写过索引缓冲 | 改成先读回，或使用不写入的索引缓冲。不改动索引时按"不写 + 需要数照记"处理 |
| `so_drawauto` 画不出东西，或画出缓冲里多出来的顶点 | 0 号槽没绑流输出目标；或顶点数按错的起点计算 | 日志 `DrawAuto: V vertices (… filled to byte B, vertex buffer 0 offset O, stride S)` 的三个数 | 把写过的缓冲绑到 0 号槽；顶点数按 `(已写 − 偏移) / 步长` 核对。代码在 `pan_cmdstream.c` 的 `panfrost_draw_auto_count` |
| D3D 用户态驱动日志有 `stream output #N: VS+SO variant … NOT created`，之后流输出不写、绘制正常 | 声明超出驱动的能力：不是整 vec4、步长为 0 或达到 1 KiB、元素超出步长、同一分量写两次 | 日志里的原因串，见 [reference.md](reference.md) 的"声明被拒的条件"一节 | 改声明。声明无法改动时这条声明不支持 |

## 读流输出缓冲

- 探针把缓冲预先填哨兵值，读回时逐 float 核对：没写的位置必须还是哨兵值。代码在 `d3d11probe.c` 的 `-so` 组。
- 缓冲内容对、后续绘制不对时先看偏移。日志 `stream output via XFB compute dispatch` 只传入写出的图元数，偏移要按 `写出图元数 × 每图元顶点数 × 步长` 自己计算。
- 几何着色器的流输出另有写入记录，见[几何着色器加流输出](../gs-with-so/troubleshooting.md)的"流输出写记录"一节。
