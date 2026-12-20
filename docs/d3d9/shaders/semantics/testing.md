# D3D9 专有语义的测试

本文件写点精灵加用户裁剪面的探针项。用户裁剪面与点精灵各自的读回见 [README.md](README.md) 的"用户裁剪面"与"点精灵"（`d3d9probe -states` 的 clip 相与 point 相）。

## 点精灵加用户裁剪面

工具是 `d3d9probe -pointclip`：不出画面（隐藏焦点窗口），固定功能把两个 32 像素的点精灵画进 256×256 `A8R8G8B8` 离屏渲染目标，`GetRenderTargetData` 读回固定点比对。顶点是未变换的 `XYZ|DIFFUSE`，单位矩阵，光照关，阶段 0 取顶点色，`POINTSIZE=32`、`POINTSPRITEENABLE=1`。点 A 在 NDC (0.5, 0)（像素 [176,208) 见方，绿），点 B 在 NDC (−0.5, 0)（像素 [48,80) 见方，蓝）。点大于 1 像素，走点位置几何着色器（见[设计](design.md)）。

| 判据 | 内容 |
|---|---|
| `pc_window` | 隐藏焦点窗口与 HAL 设备建成 |
| `pc_create` | 渲染目标建成并设成 0 号渲染目标，固定状态设好 |
| `pc_noclip` | `CLIPPLANEENABLE=0`：A 中心 (192,128) 绿、B 中心 (64,128) 蓝，两点之间 (128,128) 与外点 (128,40) 是深灰底 |
| `pc_clip` | `CLIPPLANEENABLE=1`、裁剪面 0 = (1,0,0,0)（单位变换下点积就是 NDC x，保留 x ≥ 0）：A 整个在保留侧照画，中心与离四角各 4 像素的 (180,116)、(203,116)、(180,139)、(203,139) 都是绿；B 整个在裁掉的一侧，中心是底色；外点是底色 |

- 两点都不跨裁剪面，按点的中心整点裁与按像素裁结果相同。读点离点边至少 4 像素，像素中心约定差半个像素到不了这些点。
- 每相一行 `pointclip: <相> draw/readback hr=<返回码> (last step <调用>)`，后接各读点 `(x,y)=0x<实际> want 0x<期望>`。
- 失败时的样子：`pc_clip` 的 B 中心读回 `0x0000ff`（蓝），是裁剪面没有生效：几何着色器的裁剪距离没存下，或片元一侧没编进裁剪距离的丢弃。`pc_noclip` 的 B 中心是底色，是点没画出来，与裁剪面无关。

运行：

```
d3d9probe -pointclip
d3d9probe -warp -pointclip
```

开发板上运行第一行（缺省路径，本驱动）；电脑上运行第二行（D3D9On12 建在 WARP 上），只验探针本身的逻辑。判据是 `RESULT ... fail=0`。

## 验证记录

| 日期 | 驱动包 | 结论 |
|---|---|---|
| 2026-11-09 | 电脑，x64，`-warp -pointclip` | `pass=8 fail=0 exit=0 mode=warp`，两相的读点都与期望相同 |
| 2026-11-09 | 电脑，x64，`-pointclip`（电脑的硬件 D3D9 驱动） | `pass=6 fail=0 exit=0 mode=default`，两相的读点都与期望相同 |
| 2026-11-10 | 开发板，30.0.1110.148，ARM64、x64、x86 `-pointclip`（会话 1） | 三个架构 `pass=6 fail=0 exit=0 mode=default`；用户态驱动日志没有 `shader create failed` 与 `Assertion failed`；同包 D3D9 整组子命令 43 次 `fail=0` |
