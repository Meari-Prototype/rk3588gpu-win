# 量化范围与 AVI 颜色字段的测试

本文件写主机单测与验证记录。

## 主机单测

单测在主机上运行，不访问硬件。

```
pwsh -NoProfile -File test\run-disp.ps1
```

| 组 | 条数 | 覆盖什么 |
|---|---|---|
| `DSP-CLR-QUANT quant range`（`test/hosttest_disp.c`） | 19 | Linkr 的 VCDB；选 Q 的九种组合；VIC 1 与 VIC 0 不压缩；VIC 16 的 Q = 0/1/2 帧逐字节与校验和；从 5 个寄存器字还原 Q 与 VIC |
| `edid_test` 的 VCDB 段（`test/edid_test.c`） | 12 | Pixio 的 QS = 1、QY = 1、422 = 1；SAMZHE 没有 VCDB，QS = 0、444/422 = 1 |

## 开发板测试

1. 接上第二个口的显示器，提交 1080p60。

   结果：`disp.ddc: read:` 之后出现 `disp.hdmi: port 1 avi rewrite: avi infoframe ... q 2` 与 `disp.hdmi: port 1 avi quant: qs 1 qy 1 vic 16 q 2 (edid declared selectable), checksum 0x55`。

2. 换模式或提交新模式。

   结果：`disp.hdmi: port 1 step 4/6: avi infoframe ... q 2 ...` 里的 Q 与新选的 Q 一致。

## 验证记录

无：本模块的主机单测覆盖选 Q、帧与压缩；开发板未专门验证这两行日志。两台板载显示器都声明 RGB 量化范围可选，有限范围压缩只由单测覆盖。
