# JPEG 解码的测试

上级：[JPEG 解码](README.md)。设计见[设计](design.md)，判定值与日志行见[参考](reference.md)，与系统组件之间的事实见[平台事实](platform.md)。

本文件写 rkjpegd 六个 profile 在电脑上的单测与开发板上的判据。解码器公共层与收尾的通用部分在[视频前端公共层的测试](../core/testing.md)，探针各组的行形见[解码探针的参考](../../testing/vdecprobe/reference.md)；本文件只写本模块自己的部分。

## 单元测试

两份都登记在 mesa 源码树（`src/rockchip/vcore/meson.build`，套件 `rkvcore`），只在 x64 主机上运行，不需要安装本驱动。在 `rk3588gpu-win` 目录下运行：

```
pwsh -NoProfile -File mesa\build.ps1 -Arch x64 -Test -Src <mesa 源码树> -BuildDir <x64 构建目录> -Target "d3d10umd_video_jpeg_state_test rkvcore_decode_jpeg_test"
```

| 组名 | 被测的部分 | 覆盖内容 |
|---|---|---|
| `d3d10umd_video_jpeg_state` | `VideoJpegState.h` | 六个 profile 的缓冲集合规则与原规则的缺省值；一帧的缓冲集合（含两份霍夫曼表、2,175 字节的表、带片控制的拒绝）；收缓冲的类型判定（收类型 10、拒类型 6）；输出描述（参考脚本五种尺寸的 NV12 与 YUY2 布局，行距、亮度地址、格式与色度偏移四种拒绝）；组库输入（libjpeg-turbo 的 `testorig.jpg` 的两张量化表与前 623 字节段头，`vcodec_jpeg_build` 成功；本帧不交量化矩阵与霍夫曼表时两个指针为空） |
| `rkvcore_decode_jpeg` | `vcore_decode.cpp` 的 JPEG 建块与 `vcore_decode_jpeg.cpp` 的结束帧 | 建解码器的四个作业槽与块大小；结束帧的各步次序与两处拒绝（缺色度填充回调、作业槽不成立）；补 EOI 的余量；色度填充回调的次数与在提交之前的次序 |

## 开发板测试

前提是 `Parameters\VideoJpeg` 为 1 并重启 GPU 设备：rkjpegd 上电后节点元数据里出现 `RKJPEGD` 节点，六个 profile 才报出（`vdecprobe -jpeg` 的 `jpeg-context` 一项判这一前提）。

1. 运行 D3D11 的 JPEG 组。

   ```
   vdecprobe-arm64.exe -d3d11caps -d3d11jpeg
   ```

   结果：`caps_jpeg` 为 `PASS` 且六个 profile 排在表尾，`caps_formats` 的 YUY2 有 `DECODER_OUTPUT`；`-d3d11jpeg` 十四项全为 `PASS`，末行的 `fail` 为 0、`exit` 为 0。

2. 判十张图的解码结果。

   每张 `d3d11jpeg-<名>` 的读回与直接提交（在 `RKJPEGD` 节点上另建上下文）的可见区逐字节相同；`gray` 的色度读回全为 `0x80`；`-yuy2` 一项同时核 YUY2 输出。`d3d11jpeg_counters` 的 `JpgFail`、`JpgTimeout` 不变。

3. 观察系统组件是否使用 rkjpegd。

   ```
   vdecprobe-arm64.exe -d3d11mfjpeg
   ```

   结果：退出码 0（三项为 `PASS` 或 `SKIP`，不判 `FAIL`），组末一行写出所用 MJPEG 解码 MFT 的友好名、是否硬件 MFT 与两项的 `JpgDone` 增量。这一行的结论写进[平台事实](platform.md)。

4. 读用户态驱动日志。

   - 每帧一行 `video: EndFrame jpeg decoder slot=<槽> frame=<帧> … outputFormat=<DXGI> gray=<0|1>`。
   - 没有 `video: EndFrame REJECT` 的 `chroma_fill`、`jobSlot`、缓冲集合与输出描述四类行，也没有 `video: EndFrame FAIL`。
   - 灰度图另有 `video: chroma fill REJECT` 时，说明输出不是 NV12 或色度别名为空。

在电脑上核对探针自身的读回与比较时，不带本驱动：两块显卡都不报 MJPEG/JPEG profile，`-d3d11jpeg` 十四项记 `SKIP`（`pwsh -NoProfile -File mesa\build-tests.ps1 -Arch x64 -Src <mesa 源码树>` 构建 x64 探针，运行 `vdecprobe.exe -d3d11caps -d3d11jpeg -anyadapter`）。
