# OpenGL 4.x 的参考

本文件写探针 `glprobe` 的 `-caps` 输出行、版本要求表的生成与判定的写法。`-tess`、`-fp64`、`-gl4` 的图样与逐项判据见[图形测试程序](../../../testing/board/graphics-probes/README.md)（`TST-BRD-PROBE`）。

## `-caps` 的输出行

| 行 | 内容 |
|---|---|
| `glprobe <版本>, timeout <毫秒> ms, mode=<子命令>` | 第一行：探针版本、看门狗的时限与子命令 |
| `session <号>, window station '<名>' (<interactive\|NON-interactive>), desktop '<名>'` | 进程所在的会话与窗口站 |
| `GLP-WGL legacy_version="<GL_VERSION>" create_context_attribs=<present\|absent>` | 旧式上下文的 `GL_VERSION`，以及 `wglCreateContextAttribsARB` 能否取到 |
| `GLP-CAPS profile=<core\|compat> version="<GL_VERSION>" glsl="<GLSL 串>" renderer="<GL_RENDERER>" requested=<主>.<次>` | 一个配置的版本串、GLSL 版本、渲染器，与成功建上下文时请求的版本 |
| `GLP-GAP profile=<…> ver=<4.x> kind=<ext\|const> name=<串名或 GL 常量名> have=<实得> need=<要求>` | 一项缺口。扩展位缺时 `have=absent need=present`；常量不足时两边是数值。没有缺口时不出现 |
| `GLP-GAP profile=<…> truncated=<项数>` | 缺口超过 128 项时，其余项仅给出个数 |
| `GLP-NEXT profile=<…> reached=<4.x\|none> first_missing=<4.x\|none>` | 该配置满足的最高级与第一个缺口的级；全部满足时后者为 `none` |
| `GLP-CONST name=<常量> query_failed gl_error=0x<码>` | 查询某个常量失败 |
| `GLP-CONST name=GL_SHADING_LANGUAGE_VERSION have=0 error=parse_failed glsl="<串>"` | GLSL 版本串解析失败 |
| `GLP-ERROR profile=<…> field=GL_VERSION value="<GL_VERSION>" reason=parse_failed` | 版本串解析失败 |
| `GLP-ERROR profile=<…> field=GL_EXTENSIONS reason=query_failed_or_too_long` | 扩展串取不到 |
| `GLP-CAPS-MISMATCH profile=<…> gl_version=<4.x> table_reached=<4.x>` | 核心配置报的版本与按表得出的最高级不同 |
| `TEST caps_<core\|compat> <PASS\|FAIL> [reason=<…>]` | 一项判据的结果。原因有 `no_create_context_attribs`、`no_context`、`gl_version_unparsable`、`table_mismatch` |
| `RESULT pass=<n> fail=<n> exit=<n>` | 末行：通过与失败的项数、退出码 |

- 每个配置先从请求 4.6 向下试到 3.2，取第一个建成且 `wglMakeCurrent` 成功的上下文。`requested=` 写的是这一次的请求版本。
- 常量在核对之前查询。层级类常量的实得值先按 `1 + floor(log2(边长))` 换算成层级数，再与要求比较。
- 电脑上的参照（NVIDIA GeForce RTX 4070 SUPER，系统 opengl32，`4.6.0 NVIDIA 610.88`）：

  ```
  glprobe 0.1, timeout 60000 ms, mode=-caps
  session 2, window station 'WinSta0' (interactive), desktop 'Default'
  GLP-WGL legacy_version="4.6.0 NVIDIA 610.88" create_context_attribs=present
  GLP-CAPS profile=core version="4.6.0 NVIDIA 610.88" glsl="4.60 NVIDIA" renderer="NVIDIA GeForce RTX 4070 SUPER/PCIe/SSE2" requested=4.6
  GLP-NEXT profile=core reached=4.6 first_missing=none
  TEST caps_core PASS
  GLP-CAPS profile=compat version="4.6.0 NVIDIA 610.88" glsl="4.60 NVIDIA" renderer="NVIDIA GeForce RTX 4070 SUPER/PCIe/SSE2" requested=4.6
  GLP-NEXT profile=compat reached=4.6 first_missing=none
  TEST caps_compat PASS
  RESULT pass=2 fail=0 exit=0
  ```

## 版本要求表的生成

- 生成器是 `mesa/tests/glprobe/gen_glprobe_reqs.py`，输出同目录的 `glprobe_reqs.h`。在 mesa 源码树根运行，尖括号处换成 `rk3588gpu-win` 仓库的路径：

  ```
  python <rk3588gpu-win 仓库>\mesa\tests\glprobe\gen_glprobe_reqs.py --version-src src/mesa/main/version.c --extensions-table src/mesa/main/extensions_table.h
  ```

- 输入之一 `src/mesa/main/version.c`：取 `ver_4_0` 至 `ver_4_6` 七个块的条件项。块内的上一级累加项（`ver_4_N`）跳过，由运行时的逐级判定代替。
- 输入之二 `src/mesa/main/extensions_table.h`：取 `EXT(<串名>, <位名>, …)` 行，把扩展位换成该位对应的全部 GL 扩展串名。位名自己的串排在第一位。
- 每级仅列该级新增的条件。扩展项写成一组串名，任一出现在扩展串里即算满足；常量项写成"下限"，由探针查询后比较。
- 生成文件第一行注释写出生成命令与两个输入文件的相对路径。该文件不手工修改；mesa 更新后重新运行生成器。
- 生成器遇到下列情况时报错退出，不猜：

  | 情况 | 报错内容 |
  |---|---|
  | `version.c` 缺某一级的块 | `version.c has no ... block` |
  | 条件里含“或”运算符 | ``level %d has an `\|\|` condition (...)`` |
  | 常量项不在生成器的固定表里 | `uses unknown constant` |
  | 条件项无法解析 | `has an unparsed condition` |
  | 扩展位在 `extensions_table.h` 里没有行 | `extension table has no row for bit` |

- 当前生成的结果是 7 个级、61 项扩展条件、14 项常量条件。

## 常量查询与换算

| 版本判定里的常量项 | 探针查询 | 换算 |
|---|---|---|
| `GLSLVersion` | `GL_SHADING_LANGUAGE_VERSION` | 解析成整数，`"4.60 NVIDIA"` → 460 |
| `MaxTextureSize` | `GL_MAX_TEXTURE_SIZE` | 原值 |
| `MaxRenderbufferSize` | `GL_MAX_RENDERBUFFER_SIZE` | 原值 |
| `MaxCubeTextureLevels` | `GL_MAX_CUBE_MAP_TEXTURE_SIZE` | `1 + floor(log2(边长))` |
| `Max3DTextureLevels` | `GL_MAX_3D_TEXTURE_SIZE` | `1 + floor(log2(边长))` |
| `MaxArrayTextureLayers` | `GL_MAX_ARRAY_TEXTURE_LAYERS` | 原值 |
| `Program[MESA_SHADER_VERTEX].MaxUniformBlocks` | `GL_MAX_VERTEX_UNIFORM_BLOCKS` | 原值 |
| `MaxVertexAttribStride` | `GL_MAX_VERTEX_ATTRIB_STRIDE` | 原值 |

- 每次查询之前先清掉遗留的 GL 错误；查询之后有错误时打印 `GLP-CONST` 行，该项按 0 比较。
- 扩展串在 3.0 及以上用 `glGetStringi` 逐个取，2.x 用 `glGetString(GL_EXTENSIONS)`。查找按整词比较，`GL_ARB_texture_view_x` 不算命中 `GL_ARB_texture_view`。

## 判定

- 核心配置：`GL_VERSION` 的主次版本（主 × 10 + 次）必须等于按表得出的 `reached`。不等时判 `FAIL`，并打印两个值。
- 兼容配置：上下文建成即判 `PASS`。兼容配置的扩展与常量缺口仍然打印，供查证。
- 退出码：

  | 码 | 含义 |
  |---|---|
  | 0 | 全部判据通过 |
  | 1 | 有判据项失败 |
  | 2 | 窗口、像素格式或旧式上下文失败 |
  | 4 | 看门狗超时（`-t` 修改时限，缺省 60000 ms） |
  | 10 | `abort()` |
  | 64 | 用法错误 |
  | `0xC00000xx` | 崩溃，先打印 `CRASH` 段 |
