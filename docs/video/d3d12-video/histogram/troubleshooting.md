# 解码直方图与解码时转换的排障

本文件写解码直方图与解码时转换出错时的现象、原因与处理。设计见 [design.md](design.md)，日志行的原文见 [reference.md](reference.md)。

| 现象 | 原因 | 处理 |
|---|---|---|
| 开解码时转换的解码列表关表时回 `0x80070057`，驱动日志里这一帧没有 `pfnDecodeFrame` 一行，`pfnGetCaps(video)` 只有类 46、没有类 3 与类 18 | 应用给的 `ConversionArguments.pReferenceTexture2D` 为空。运行时不把这次 `DecodeFrame1` 转给驱动；API 说明没有写参考纹理可以为空（见 [design.md](design.md)"解码时转换"一节） | 应用开转换时给参考纹理（原生输出的那一层）。驱动不用改：驱动没有收到这次调用 |
