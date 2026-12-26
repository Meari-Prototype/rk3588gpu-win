#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HOST
"""host-ci.py：按改动选出电脑上的增量编译与单测，依次运行，写 test-report.json。

用法（只用标准库，在任意目录下运行）：
  python -I tools/ci/host-ci.py [--base <ref>] [--asan] [--analyze] [--analyze-baseline] [--fresh] [--list]
          [--skip <类>[,…]] [--skip-item <项名>]… [--jobs <n>] [--json] [--profile] [--paths <路径…>]
          [--paths-file <清单>] [--mesa-src <目录>] [--mesa-build <目录>] [--tables <JSON>] [--root <工作树>]
  python -I tools/ci/host-ci.py --legacy [--base <ref>] [--paths …] [--paths-file …] [--skip <类>[,…]]
    只供 test/run-changed.ps1 调用：只选 build、host、tool 三类与 doc-lint 的文件，打印一行 JSON，不运行。
  python -I tools/ci/host-ci.py --unittest-cases <JSON> -m unittest discover …（本文件自己调用）
    Python 单测的每一项都经它运行：输出与 python -m unittest 逐字相同、退出码相同，另把每个用例的用时写进 JSON。

改动的文件：
  --base（缺省 main）与 HEAD 的合并基之后提交的改动、相对 HEAD 未提交的改动（含暂存）与未跟踪且未被忽略的文件，
  三者的并集，即 git diff --name-only <base> 加上未跟踪的文件。改名按删除与新增两个路径计（--no-renames）。
  给 --paths 或 --paths-file 时只用给出的路径（逗号分隔、每行一个，\\ 换成 /），不问 git。

选择：每个改动的文件逐个判断，一个文件可以选中多项。路径比较不分大小写。各表在本文件开头，是选测映射的唯一一份
（同一张表按文件展开后也是结果缓存的输入清单，见下文"结果缓存"；test_host_ci.py 逐文件核对 tools/ 下的每个文件都
至少被一项覆盖，没有覆盖的文件在运行期写 NOTE）：
  host     主机自测 test/run.ps1 -Only fw|uapi 与 test/run-<名>.ps1（run-changed.ps1 除外）。每项的依赖：
           脚本正文里写出的、以仓库顶层目录开头的 .c（driver\\x.c、test\\x.c、hdmirx\\x.c 等），按 #include "…"
           逐层找出的头文件（依次在包含者所在目录、该脚本给 cl 的 /I 目录、driver/、test/compat/ 下找，找不到的是
           系统头；/I 目录见 script_inc_dirs，从正文读出，run.ps1 按组各读各的），正文里提到的 test/ 下的辅助脚本
           （如 hostcl.ps1），脚本自身，test/<名>/ 目录（run-core.ps1 对应 test/core/，run-kshim.ps1 对应
           test/kshim/；<名> 含连字符时另认连字符换成下划线的目录，run-rga3-oracle.ps1 另对应 test/rga3_oracle/）
           与该目录下各 .c（不含子目录）按同样规则逐层找出的头文件（脚本按目录取这些 .c，正文不写
           文件名；目录之外的头文件也就归这个脚本），以及 HOST_EXTRA 表另记的文件。idd\\test\\run.ps1（随包发布的
           虚拟显示器单测）不在 test\\ 下、名字也不是 run-<名>.ps1，不适用上面两条约定，在 host_tests 里单列一项：
           输入是 idd\\test\\ 整目录、这些 .cpp 逐层包含的 idd\\*.h 与它读的驱动源文件、板上脚本、两份切片。run.ps1 按组拆开：
           fw 另含 tools/fwparse.py 与 firmware/mali_csffw.bin，uapi 另含 test/compat/。
           tools/env-dedup.ps1 与选测本身（test/run-changed.ps1、本文件）改动时选中全部主机自测。
           脚本按目录取、正文不写文件名的源文件记在 DIRECTORY_SOURCES 表：run-kshim.ps1 编 driver/ 下全部 .c（与
           这些 .c 包含的 .h；common/ 下的纯头由这些 .c 包含），driver/ 下任一 .c、.h 或 common/ 下的 .h 改动且该脚本
           存在时选中它：内核状态机测试直接编译生产源文件。
           脚本不存在时不出现在表里，对应的改动不选它，也不报错。
  build    编译检查：BUILD_CHECKS 表，写法同 tool；选中的项排在 host 与 tool 之前，后面的自测用到其中编出的程序。
  tool     工具自测：TOOL_TESTS 表。改动的文件匹配某行的路径前缀，或文件名等于该行的 leaf 时选中。tools/test/ 下
           不在表里的测试与原因见 TOOL_TESTS_EXCLUDED。
  py       tools/test/ 下的 Python 单测：PY_TESTS 表按路径前缀选；改动的 tools/test/test_*.py 选中它自己。
  compile  driver/ 下改动的 .c（仍存在的）：test/compile-kernel-one.ps1 一次编译这些文件（ARM64 /kernel /W4 /WX，
           缺省加 MSVC /analyze；给 --no-analyze 时关）。只改了 compile-kernel-one.ps1 本身、没有改动的 .c 时编
           KERNEL_ONE_SAMPLE 一份。改动涉及 driver/ 或 common/ 下的非文档文件且 driver/rk3588gpu.vcxproj 存在时，另选
           一项 kernel-ltcg（经 --kernel-ltcg-msbuild 增量运行 64 位 MSBuild Release|ARM64 LTCG，要求 0 警告 0 错误）；
           common/ 的头由 GPU 内核驱动包含，改了要重编驱动。
  mesa     改了 mesa/ 下的文件、tools/pkg/abi-headers.txt 或它列出的 driver/ 文件时：这些文件经
           tools/pkg/build-batch.py 的 dirty_components 求出组件，按 COMPONENT_SUITES 换成 meson 套件，用
           mesa/build.ps1 -D3d12 -Arch x64 -Test -Suites 只编选中测试依赖的目标并运行它们（增量编译检查与 meson test
           一次完成）。mesa 源码树与 x64 构建目录缺省按槽位推出（见 mesa_slot），找不到时该项失败并写明路径。
           mesa/cross/ 下的机器文件按 CROSS_SCOPES 整名查用它的架构与构建档：不涉及 x64 的 D3D12 档时不选这一项。
           只能在 mesa/build.ps1 -Tests 那一档里编的套件（d3d10umd 前端单测与 gallium panfrost 单测，-D3d12 的目录里没
           有登记）另成一项，用槽位 mesa/build/<x>-tests-x64 或主工作树的 mesa/build/tests-x64，命令为
           mesa/build.ps1 -Tests -Arch x64 -Suites：选测与归属核对的口径同上，目录没配置过时写明先配一次。
           构建目录的归属与 arch 一项相同（见下）：存的配置不全属于本工作树时记 SKIP，不改写、不编译。
  arch     多架构增量编译（L1）：与 mesa 一项同一批文件，经 dirty_components 求出组件，按 COMPONENT_PROFILES
           换成构建档；另有 BUILD_SCRIPT_PROFILES 表记的 mesa/ 之外的构建脚本。每档在它编的每个架构（ARM64、x64、
           x86）上各一项，用槽位已有的构建目录增量编译，命令照 tools/pkg/build-total.sh 的 arch_line（ARCH_PROFILES），
           不传 -DriverDir 等会引起构建脚本改写配置的参数。下列情况该项记 SKIP 并写原因，不算失败：工作树既不是主
           工作树也不是槽位 <主工作树名>-wt-<字母>；mesa 源码树、构建目录不在或没配置过（没有 build.ninja）；构建目录
           存的源码目录、路径类选项（Profile.path_opts）或登记的机器文件不属于本工作树（foreign_config，只读
           meson-info/ 与 meson-private/cmd_line.txt）；改动只有机器文件（增量构建沿用第一次配置时的编译器、链接器、
           已找到的依赖与 [built-in options]，见 CROSS_ONLY）；cl 档的头替身不在本工作树（opencl_winshim，槽位里总是如此）；运行前
           另有进程的命令行写着该构建目录（busy_with，本进程及其祖先除外）。归属不符时原因里给出改法及其后果（-Clean
           清空或删掉构建目录、全量编译，由目录原主或维护者决定）。只改机器文件与 cl 档记 SKIP 时另写 NOTE，写出要做的
           事（TODO_NOTES）。组件编进 kmod 时（COMPONENT_SUITES 里有 kmod）另加一项 Linux 来宾档（GUEST_*），探查时同样
           核对归属。构建脚本把产物拷进 <工作树>/mesa/out/，每项结束后移进运行目录的 mesa-out/（take_mesa_out）。
  check    改动里有 doc-lint 查的文件时运行一次 python -I tools/gw.py check --base <base>；给 --paths 时改为
           --paths-file，只列仍存在的文件。哪些文件要查取 tools/doc-lint.py 的 classify（见 doc_lint_classify），
           与检查器本身同一处，本文件不另记。改动了 driver/*.c 或 tools/fmtcheck.py 且该脚本存在时，另选一项
           fmtcheck（核对日志格式串占位符与实参个数）。另有三项静态闸门（tools/ci/static-gates.py，见
           static_gate_items）：改动了 tools/ 下的 .py 时选 ruff-f（ruff --select F，只查改动的文件）；改动了
           driver/*.c、*.h 时选 unref（没有产品调用者的函数，名单 tools/ci/unref-known.txt）与 ccn（圈复杂度超过 50
           的函数只许降，基线 tools/ci/ccn-baseline.txt，只量改动的文件）；本机缺 ruff 或 lizard 时该项记 SKIP。
           --base 下全部非文档改动文件都只改了注释行时，自动选上一项
           comment-diff（tools/comment-diff.ps1），结果写进 test-report.json。运行前另扫描 tmp/（有限深度，跳过
           ci-host、heavy、gw 与 test_*），发现 .git、ref/ 或 mesa/tests/out/ 副本时写 NOTE。
  --legacy 只出 build、host、tool 三类与 doc-lint 的文件清单（旧 run-changed.ps1 的范围加编译检查），
           文件清单的规则见 lintable。给 --skip 时去掉这几类的项；check 在其中时文件清单为空（doc-lint 是
           run-changed.ps1 里的 check 一类）。出包时 tools/build.ps1 经 run-changed.ps1 -Skip tool,check 用它。
  有改动而一项都没选中时另写一行 NOTE，列出这些文件（最多 UNOWNED_SHOWN 个，另写总数）：漏选在终端上看得见。
  有选中的项时，除 check 一类外没有一项覆盖的改动（.md 文档除外）同样写一行 NOTE。

结果缓存（主工作树的 tmp/ci-host/cache.json，与 tools/pkg/build-total.sh 的输入指纹同一个做法）：
  缓存只有一份，在被测工作树所属的主工作树下（heavy.shared_root：经 git rev-parse --git-common-dir 找到），各槽位与
  主工作树共用：同一份输入在任一工作树 PASS 过，别的工作树直接沿用。
  一项的指纹由三部分组成，三部分的原文都写进缓存与报告（报告该项的 cached.parts），逐项可核对：
    files   这一项读的全部文件，按选测表逐文件展开（前缀与 leaf 展开成仓库里现有的文件，主机自测取它的依赖闭包，
            compile 一项取改动的 .c 与它们逐层包含的头，check 一项取它要查的改动文件），另加运行项的工具本身
            （TOOL_SELF：本文件、tools/gw.py 与 tools/gwlib/）。每个文件的哈希用 git hash-object 取，与检出时的换行
            转换无关、含未提交的改动、未跟踪的文件按内容算（与出包的输入指纹同一口径）。文件增减与内容改动都换指纹。
    command 运行它的命令行，运行目录写成 {run} 占位（每次运行都不同的路径不进指纹），本工具与被测工作树下的绝对路径
            写成仓库相对的写法（portable：工作树的位置不进指纹），另加本工具给它设的环境变量（例如 --analyze 的 _CL_）。
    tools   python、pwsh 与编译器的版本行（tool_versions），另加影响结果的环境变量（FINGERPRINT_ENV）。
  指纹与缓存里记的上一次 PASS 相同时记 CACHED，不重跑，报告该项的 cached 写来源运行目录（from，相对它的工作树）、
  那个工作树（worktree，旧条目没记时为主工作树）、指纹与三部分；终端一行
    CACHED <项名> (from <工作树目录名> <运行目录>, fingerprint <前 12 位>)
  （多于一个时合成一行，其余进日志），末行 HOST-CI: PASS (<n> item(s), <m> cached)。
  --fresh 全部重跑；每项跑完 PASS 后把新指纹连同运行目录与工作树写回。几个 host-ci.py 同时读写时经文件锁 CACHE_LOCK
  （cache_lock）轮流，读也取锁（Windows 上别的进程开着文件时替换不了它）；写回时在锁里读、增改、整份原子替换（先写
  cache.json.tmp 再 os.replace），各自的条目都留下。CACHE_LOCK_SECONDS 秒内取不到锁时按读不出或写不出处理。
  写回之前再核一次输入文件的修改时刻与大小：同一个工作树里另一会话同时改代码、项运行期间输入变了的项不写缓存（NOTE
  写出是哪几项）——否则会把改之前的内容当成这次的结果。
  不缓存的三种情形（宁可不缓存，不做假 PASS）：kind 是 mesa、arch（它们的输入是整棵 mesa 树与构建目录，选测表不枚举）；
  拿不到某个工具版本行（版本写成 unknown 时）；这一项的输入文件展开不出来（表里找不到它的行，例如临时仓库里的桩）。
  在 CACHE_KINDS 里、可以缓存的项，报告该项另有 cached 与 fingerprint；缓存读不出时按没有缓存处理并写 NOTE。
--asan：主机自测脚本按 param 块分三种。声明 -NoAsan 的缺省开 ASan，本工具不传 -NoAsan，给不给 --asan 都开；
  声明 -Asan 的只在给 --asan 时加 -Asan；两样都没有的照常运行，给 --asan 时在该项写明没有开。mesa、arch 不受影响。
--analyze / --no-analyze：compile 一项缺省给子进程设环境变量 _CL_=ANALYZE_CL（给 --no-analyze 时关闭；cl 把它接在命令行之后，盖过脚本写的 /analyze-；各开关的
  原因写在 ANALYZE_CL 处：只分析本仓库的代码，不分析 WDK 等尖括号包含的外部头）。cl 为盖过 /analyze- 写一行 D9025
  警告，compile-kernel-one.ps1 因此判失败；本工具改按它写的每个文件的日志复判：cl 退出码为 0 且除这一行之外没有
  warning/error 行才算通过。驱动代码自身有分析告警时判 FAIL，去重后全部写进报告该项的 diagnostics，终端列前
  ANALYZE_SHOWN 条。已知告警表 ANALYZE_KNOWN（已判误报，附理由）与存量基线 ANALYZE_BASELINE（不写理由，仅作棘轮缩减）
  合起来按文件、告警码、函数（取自 cl 写的 <名字>.nativecodeanalysis.xml）与条数放过存量告警，同一组两表同时命中时取
  两表允许条数的较大值且不重复计数；超出或新增的组判 FAIL，告警变少或消失时写 NOTE 提示删减。--analyze-baseline 把
  driver/*.c 全量以 /analyze 编译一遍并重生成存量基线（排除已被已知告警表完全覆盖的组）。
--skip <类>：不运行这几类（check、compile、build、py、tool、host、mesa、arch），在报告里记 SKIP，不算失败。
  --legacy 时这几类不出现在输出里（见上）。写了 KINDS 以外的名字时报错（参数错误；--legacy 时打印 error 一项）。
--skip-item <项名>：不运行这一项（项名照 --list 的写法，不分大小写，可重复），记 SKIP（skipped by --skip-item），也不
  沿用缓存。用途：选中的项里有整份慢测、改用 -k 选测另跑时，其余各项照常经本脚本运行。名字不是选中的项时报错（参数
  错误），列出选中的项。

全机名额与构建目录锁（tools/gwlib/heavy.py；锁文件在主工作树的 tmp/heavy/，各工作树共用）：
  heavy 的项（HEAVY_KINDS 各类与慢测名单 SLOW_TABLE 里的长测，见 mark_heavy）运行前取一个全机重任务名额，缺省全机
  2 个：几个工作树同时跑本脚本时，同时进行的编译与长测不超过名额数。共用构建目录的项运行前取该目录的独占锁：共用
  test/out 的一条线（host_lane）取 <工作树>/test/out，mesa 与 arch 取各自的构建目录。先取目录锁、再取名额（与
  test/run*.ps1、出包脚本同一次序）。取不到时第一次立即、之后每 60 秒打印一行并等待，不判失败：
    HEAVY-WAIT: <n> heavy job(s) running (<谁>, <起始时刻>, <命令>; …); waiting
    BUILD-DIR-BUSY: <目录> held by <谁> since <时刻>; waiting
  这两行在等待时立即打印（--json 时打到标准错误）；项的秒数从取到之后算起，等待的秒数记报告该项的 heavy_wait，等过
  1 秒以上的项另合写一行 NOTE。持有时给项设 GPUWIN_HEAVY_HELD=1 与 GPUWIN_BUILD_DIRS_HELD，项里再取同一把锁的脚本
  （test/run*.ps1）见到就不再取。
慢测：本工具给运行的每一项设 GPUWIN_SLOW_TEST_OK=1。慢测名单里的文件（tools/test/_slow_guard.py 判定）直接运行而
  没有选择用例时拒绝，经本工具按改动选中时整份运行，名额另管同时运行的数目。
单项用时预算：每项上一次 PASS 的用时记在主工作树的 tmp/ci-host/last-pass.json（与缓存同一把锁，各工作树共用）。跑完
  的项比它上一次 PASS 慢 BUDGET_RATIO 倍以上且超过 BUDGET_MIN_SECONDS 秒时，报告该项记 budget，终端写一行
    TEST-BUDGET: <项名> took <秒> s (last pass <秒> s)
  末行括注 <k> over budget，判定不变。
单项挂住：跑了超过上一次 PASS 用时 HANG_RATIO 倍（至少 HANG_MIN_SECONDS、至多 HANG_MAX_SECONDS 秒；没有记录时
  HANG_NEW_SECONDS 秒，环境变量 GPUWIN_TEST_HANG_SECONDS 改这个上限）仍没结束的项，连同它起的子进程一并结束，判 FAIL，
  末行写 TEST-HANG，并发时也不单独重跑。

运行：各项在仓库根下运行，输出写 tmp/ci-host/<yyyyMMdd-HHmmss>/<序号>-<项名>.log。build 一类先依次跑完；其余分三路
  同时进行（JOBS 一处写明分法与理由）：host 与 compile（加 test-tools）一条线依次运行，mesa 与 arch 一条线依次运行，
  其余各项占 --jobs 个并发位（缺省 JOBS，即逻辑核数，最多 18）。全部跑完之后，并发时失败的项单独再跑一次，日志 <序号>-<项名>-alone.log，
  结果取这一次，报告该项另有 parallel（并发那次的 status、exit、log、last_line），note 写明两次。--jobs 1 时各项依次
  运行，不重跑。终端不超过 25 行：
  首行改动数与范围，每项一行（结果、项名、秒数，失败的写末行，SKIP 的写原因；arch 的 SKIP 合成一行，因占用而 SKIP 的
  各自一行；CACHED 的写来源运行目录，多于一个时合成一行并各自进日志；单独再跑过的项在秒数后写并发时的退出码），
  单独运行的项超过 SLOW_SECONDS 秒的各一行 SLOW，超出用时预算的各一行 TEST-BUDGET，报告路径，末行
  HOST-CI: PASS (<n> item(s)[, <m> cached][, <k> over budget]) 或 HOST-CI: FAIL (<j> of <n>[, <k> over budget])；
  超出的行写同目录的 host-ci.log。等名额与目录锁的行在等待时即打印，不计入这 25 行。
  --list 只列出选中的项与原因，不运行、不写报告，末行 HOST-CI: LIST (<n> item(s); nothing was run)；超过 SHOWN_MAX
  个字符的行在终端截断，全文进日志。
  --profile 只读上一份报告（tmp/ci-host/test-report.json），打印它记的最慢 PROFILE_TOP 个用例，不选测、不运行、不写报告，
  末行 HOST-CI: PROFILE (<k> of <n> case(s))。T35、T36 一类"哪一项慢、慢在哪"的问题按它找。

逐用例用时：报告每项另有 cases（该项最慢的 CASES_TOP 条）与 case_count（记下的用例数）。两类来源不同，报告的 case_source：
  unit  Python 单测：该项经本文件的 --unittest-cases 运行，自定义的结果类在 stopTest 里记 setUp、用例与 tearDown 的
        墙钟，名字是 test.id()（<模块>.<类>.<用例>）。
  line  PowerShell 与其他项：脚本没有逐用例的结构，按输出行到达的时间估算——一行的用时是它到达的时刻减去上一行到达的
        时刻（第一行减去启动时刻），即这一行报告的那一步花了多久；名字是那一行的原文（截到 CASE_NAME_MAX 个字符）。
        pwsh 写管道可能有缓冲，几条挤在一起时误差落在这一档，慢的那一行仍看得见。

test-report.json（UTF-8 无 BOM）写到 tmp/ci-host/<运行>/，再复制为 tmp/ci-host/test-report.json。
  tools/gc.py 把 tmp/ci-host/ 的每个子目录当作一次运行，按顶层 result 判通过，保留最近 3 次通过与 1 次失败。
  字段：schema（1）、tool（host-ci）、result（PASS | FAIL）、started、finished、seconds、root、branch、head、
  issue（推不出时为 ""）、scope（base | paths）、base、base_commit（合并基）、options（asan、analyze、fresh、skip、
  skip_items、jobs）、
  changed_files、items（name、kind、command、why、status（PASS | FAIL | SKIP）、exit（没启动时为 null）、
  seconds、alone（本次运行里同一时刻没有别的项在跑）、case_source（unit | line | ""）、case_count、cases
  （[{name, seconds, status}]，最慢的前 CASES_TOP 条）、last_line、log、note；可以缓存的项另有 fingerprint
  （这次算出的指纹）与 cached（沿用了上一次 PASS 时：from（来源运行目录）、worktree（它的工作树）、fingerprint、
  finished、parts（files、command、tools 三部分的原文）、last_line）；取过名额或目录锁的项另有 heavy_wait（等待的
  秒数）；超出用时预算的项另有 budget（last_pass、from、worktree）；--analyze 时 compile 一项另有
  diagnostics 与 known_diagnostics；arch 一项移走产物时另有 mesa_out；并发时失败而单独再跑过的项另有 parallel）、
  counts（pass、fail、skip、cached、over_budget）、notes、run_dir。

退出码：0 全部通过或没有要运行的项；1 有项失败，或 --legacy 时选择出错（含下面的参数错误）；2 参数错误（--base 不是
提交、清单读不出、--skip 的类名不对、--skip-item 的项名不是选中的项）。
"""

from __future__ import annotations

import argparse
import ast
import fnmatch
import hashlib
import importlib.util
import json
import os
import platform
import posixpath
import re
import shutil
import subprocess
import sys
import threading
import time
import xml.etree.ElementTree as ET
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
from datetime import datetime
from pathlib import Path

# 不写 __pycache__，原因见 tools/gw.py 的同一设置。
sys.dont_write_bytecode = True
TOOLS = Path(__file__).resolve().parents[1]
if str(TOOLS) not in sys.path:
    sys.path.insert(0, str(TOOLS))

try:
    from gwlib import common  # noqa: E402
except ImportError:
    class _FallbackCommon:
        REPO_ROOT = TOOLS.parent

        class GitError(RuntimeError):
            pass

        @staticmethod
        def repo_root(root=None) -> Path:
            return TOOLS.parent if root is None or str(root) == '' else Path(root).resolve()

        @staticmethod
        def git(root, *args: str, check: bool = True) -> str:
            cmd = ['git', '-C', str(root), *args]
            env = None
            if 'GIT_CONFIG_COUNT' not in os.environ:
                env = dict(os.environ)
                env['GIT_CONFIG_COUNT'] = '1'
                env['GIT_CONFIG_KEY_0'] = 'core.fsmonitor'
                env['GIT_CONFIG_VALUE_0'] = 'false'
            try:
                p = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace', env=env)
            except OSError as e:
                raise _FallbackCommon.GitError(f'cannot run git: {e}') from e
            if check and p.returncode != 0:
                raise _FallbackCommon.GitError(f"{' '.join(cmd)} exited {p.returncode}: {p.stderr.strip()}")
            return p.stdout.rstrip('\r\n')

        @staticmethod
        def worktree_top(root) -> Path | None:
            try:
                out = _FallbackCommon.git(root, 'rev-parse', '--show-toplevel')
            except _FallbackCommon.GitError:
                return None
            return Path(out).resolve() if out else None

        @staticmethod
        def main_worktree(root) -> Path | None:
            r = Path(root).resolve()
            top = _FallbackCommon.worktree_top(r)
            if top is None or top != r:
                return None
            try:
                c = _FallbackCommon.git(r, 'rev-parse', '--path-format=absolute', '--git-common-dir')
            except _FallbackCommon.GitError:
                return None
            cd = Path(c).resolve()
            return cd.parent if cd.name == '.git' else None

        @staticmethod
        def write_text(path, text: str, exclusive: bool = False) -> None:
            p = Path(path)
            p.parent.mkdir(parents=True, exist_ok=True)
            with open(p, 'xb' if exclusive else 'wb') as f:
                f.write(text.encode('utf-8'))

        @staticmethod
        def rel(path, root) -> str:
            p = Path(path).resolve()
            try:
                return p.relative_to(Path(root).resolve()).as_posix()
            except ValueError:
                return p.as_posix()

        class Output:
            def __init__(self, command: str, root, json_mode: bool = False,
                         max_lines: int = 30, log_path=None):
                self.command = command
                self.root = Path(root)
                self.json_mode = json_mode
                self.max_lines = max(max_lines, 3)
                self.log_path = Path(log_path) if log_path else None
                self.lines: list[str] = []
                self.fields: dict = {}
                self._log: list[str] = []
                self._details = 0

            def add(self, line: str) -> None:
                parts = str(line).splitlines() or ['']
                self.lines.extend(parts)
                self._log.extend(parts)

            def detail(self, line: str) -> None:
                parts = str(line).splitlines() or ['']
                self._log.extend(parts)
                self._details += len(parts)

            def data(self, **kv) -> None:
                self.fields.update(kv)

            def finish(self, code: int, summary: str) -> int:
                if self.json_mode:
                    obj = {'command': self.command, 'exit': code, 'summary': summary, 'lines': self.lines}
                    obj.update(self.fields)
                    print(json.dumps(obj, ensure_ascii=False))
                    return code
                total = self.lines + [summary]
                log = self.log_path
                if log is None and (self._details or len(total) > self.max_lines):
                    log = self.root / 'tmp' / 'gw' / f'{self.command}.log'
                if log is not None:
                    _FallbackCommon.write_text(log, '\n'.join(self._log + [summary]) + '\n')
                if not self._details and len(total) <= self.max_lines:
                    shown = total
                else:
                    keep = min(len(self.lines), self.max_lines - 2)
                    more = len(self.lines) - keep + self._details
                    shown = self.lines[:keep] + [f'... {more} more line(s) in {_FallbackCommon.rel(log, self.root)}', summary]
                for s in shown:
                    print(s)
                return code

        @staticmethod
        def add_common_args(parser) -> None:
            parser.add_argument('--root', default=None,
                                help='repository root (default: the repository that holds this tool)')
            parser.add_argument('--json', action='store_true', help='print one JSON object instead of text')

        @staticmethod
        def setup_stdio() -> None:
            for s in (sys.stdout, sys.stderr):
                if hasattr(s, 'reconfigure'):
                    try:
                        s.reconfigure(encoding='utf-8', errors='replace')
                    except (OSError, ValueError):
                        pass

    common = _FallbackCommon()  # type: ignore[assignment]

try:
    from gwlib import cpu  # noqa: E402
except ImportError:
    class _FallbackCpu:
        @staticmethod
        def apply(policy: str = 'off', pid: int | None = None) -> None:
            return None

        @staticmethod
        def recommended_pytest_workers(active: int = 1) -> int:
            return max(1, (os.cpu_count() or 1) // max(1, active))

    cpu = _FallbackCpu()  # type: ignore[assignment]

# tools/gwlib/heavy.py 不存在时不用全机名额与文件锁，照常运行；在场时行为不变。
try:
    from gwlib import heavy  # noqa: E402
    _HEAVY_AVAILABLE = True
except ImportError:
    _HEAVY_AVAILABLE = False

    class _FallbackHeavy:
        _MAIN: dict = {}

        class Timeout(Exception):
            pass

        class Held:
            def __init__(self) -> None:
                self.waited = 0.0
                self.env: dict[str, str] = {}

            def release(self) -> None:
                return None

            def __enter__(self) -> '_FallbackHeavy.Held':
                return self

            def __exit__(self, *args) -> None:
                self.release()

        @classmethod
        def shared_root(cls, root: str | Path | None = None) -> Path:
            r = Path(root or common.REPO_ROOT).resolve()
            if r not in cls._MAIN:
                cls._MAIN[r] = common.main_worktree(r) or r
            return cls._MAIN[r]

        @classmethod
        def acquire(cls, *args, **kwargs) -> '_FallbackHeavy.Held':
            return cls.Held()

        @classmethod
        def exclusive(cls, *args, **kwargs) -> '_FallbackHeavy.Held':
            return cls.Held()

        @staticmethod
        def infer_weight(command: str) -> int:
            return 1

        @staticmethod
        def token_count() -> int | None:
            return None

    heavy = _FallbackHeavy()  # type: ignore[assignment]

MAX_LINES = 25
# 终端一行最多的字符数：运行时 SKIP 的原因、--list 的各行超出时截断，全文在报告或日志。归属不符的原因常有数百字符。
SHOWN_MAX = 240
# 每项最多记几个选中它的文件：够看出原因，几千个改动时不撑大输出。
WHY_MAX = 3
# 逐用例用时：报告每项记最慢的这几条；--profile 打印上一份报告里最慢的这几条；逐用例用时的名字截到字符数（按输出行
# 估的项取那一行原文）。
CASES_TOP = 10
PROFILE_TOP = 20
CASE_NAME_MAX = 120
# 单独运行（本次运行里同一时刻没有别的项在跑）而超过这么多秒的项在末行之前打一行 SLOW：并发时的秒数含争用，不算数。
SLOW_SECONDS = 120
KINDS = ('check', 'compile', 'build', 'py', 'tool', 'host', 'mesa', 'arch')
ABI_LIST = 'tools/pkg/abi-headers.txt'
BUILD_BATCH = 'tools/pkg/build-batch.py'
DOC_LINT = 'tools/doc-lint.py'
KERNEL_ONE = 'test/compile-kernel-one.ps1'
FMTCHECK = 'tools/fmtcheck.py'
STATIC_GATES = 'tools/ci/static-gates.py'
UNREF_KNOWN = 'tools/ci/unref-known.txt'
CCN_BASELINE = 'tools/ci/ccn-baseline.txt'
STATIC_GATE_NAMES = ('ruff-f', 'unref', 'ccn')
KERNEL_VCXPROJ = 'driver/rk3588gpu.vcxproj'
MSBUILD_DEFAULT = r'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\MSBuild\Current\Bin\amd64\MSBuild.exe'
MSBUILD_ENV = 'GPUWIN_MSBUILD'
NUGET_ENV = 'RK3588GPU_NUGET_ROOT'
# 扫描 tmp/ 下的仓库或参考目录副本时跳过工具自用目录与单测临时目录。
TMP_SKIP_DIRS = frozenset(('ci-host', 'heavy', 'gw'))
# 与 tools/comment-lexer.ps1 的 Get-DocCommentKind 保持同一张支持注释词法的文件类型表。
COMMENT_BY_LEAF = {
    'meson.build': 'meson',
    'meson.options': 'meson',
    'meson_options.txt': 'meson',
    'cmakelists.txt': 'cmake',
}
COMMENT_BY_EXT = {
    '.c': 'c', '.h': 'c', '.cpp': 'c', '.cc': 'c', '.cxx': 'c', '.hpp': 'c', '.hxx': 'c',
    '.rc': 'c', '.hlsl': 'c', '.comp': 'c', '.vert': 'c', '.frag': 'c', '.geom': 'c',
    '.ps1': 'powershell', '.psm1': 'powershell', '.psd1': 'powershell',
    '.py': 'python', '.sh': 'shell', '.bash': 'shell', '.cmake': 'cmake',
    '.inf': 'inf', '.bat': 'batch', '.cmd': 'batch',
    '.vcxproj': 'xml', '.props': 'xml', '.targets': 'xml', '.xml': 'xml',
    '.wprp': 'xml', '.html': 'xml', '.htm': 'xml',
}
# 只改了 compile-kernel-one.ps1 时编的一份：它经 wddmif.h 包含 rk3588gpu_wddm.h 与 WDK 的 dispmprt.h（该脚本头文件次序
# 注释所说的情形），覆盖内核态选项、WDK 头与 driver\ 头的组合；全文约 1600 行，单独编译数秒。
KERNEL_ONE_SAMPLE = 'driver/alloc.c'
# --analyze 给 compile 一项的子进程设的 _CL_（cl 把它接在脚本的命令行之后）：
#   /analyze                 盖过脚本写的 /analyze-（cl 为此写一行 D9025，复判时放过这一行）；
#   /analyze:WX-             分析告警不按 /WX 升为错误：升为错误时 cl 报出第一条分析告警就以 C2220 停下，其余告警看不到；
#                            复判仍把每条告警算作不通过，结论不变，只是列全。编译器告警照旧由 /WX 升为错误；
#   /external:anglebrackets  尖括号包含的头（WDK、SDK、CRT）算外部头；驱动自己的头一律写 "名字.h"，不在此列；
#   /analyze:external-       不分析外部头：WDK 的 km\crt\intrin.h 自身有 C28251（_setjmp 的批注不一致），分析它时凡包含
#                            WDK 头的驱动源文件都停在那里，驱动代码轮不到分析。
# 编译器对外部头的告警级别不变：脚本的 /external:W4 与外部头原先受的 /W4 同级；不加 /external:W0（加了会多一行 D9025）。
ANALYZE_CL = '/analyze /analyze:WX- /external:anglebrackets /analyze:external-'
# --analyze 不通过时终端列出的诊断条数；其余写进 host-ci.log，全部写进报告该项的 diagnostics。
ANALYZE_SHOWN = 6
# --analyze 的已知告警表（只收已判为误报的告警，附理由）与存量基线（不写理由，仅作棘轮缩减）。
ANALYZE_KNOWN = 'tools/ci/analyze-known.txt'
ANALYZE_BASELINE = 'tools/ci/analyze-baseline.txt'
KNOWN_RE = re.compile(r'^(?P<file>\S+)\s+(?P<code>C\d+)\s+(?P<func>\S+)\s+(?P<count>\d+)\s+(?P<why>\S.*)$', re.I)
BASELINE_RE = re.compile(r'^(?P<file>\S+)\s+(?P<code>C\d+)\s+(?P<func>\S+)\s+(?P<count>\d+)$', re.I)
# 一项都没选中时 NOTE 里列出的文件数。
UNOWNED_SHOWN = 8
# 改动时选中全部主机自测的文件：编译环境的导入脚本、每个主机自测都经它取 test\out 目录锁的两份文件（PowerShell 的
# 入口与持锁的 heavy.py），与选测本身（选测规则变了，按全量核一遍）。
ALL_HOST_TRIGGERS = ('tools/env-dedup.ps1', 'tools/lib/build-dir-lock.ps1', 'tools/gwlib/heavy.py', 'test/run-changed.ps1',
                     'tools/ci/host-ci.py')

# ---- 全机限流与慢测 ----
# 经全机重任务名额（tools/gwlib/heavy.py）运行的类：编译、编译检查、mesa 套件与多架构编译；另有慢测名单里的长测（见
# mark_heavy）。其余项（短的单测、工具自测、check 一类）不占名额。
HEAVY_KINDS = ('compile', 'build', 'mesa', 'arch')
# 慢测名单与它的判法：整份运行超过 120 秒的 tools/test/ 测试文件。本工具给运行的每一项设 SLOW_OK_ENV=1，名单里的文件
# 由此放行整份运行（直接运行而不选用例时它们自己拒绝）；名单里的文件同时算长测，经名额运行。
SLOW_TABLE = 'tools/test/slow-tests.txt'
SLOW_GUARD = TOOLS / 'test' / '_slow_guard.py'
SLOW_OK_ENV = 'GPUWIN_SLOW_TEST_OK'
# 单项用时预算：跑完的项比它上一次 PASS 的用时多 BUDGET_RATIO 倍以上、且超过 BUDGET_MIN_SECONDS 秒时写一行 TEST-BUDGET，
# 不改判定。60 秒以下的项抖动大（起进程、负载），不报。
BUDGET_RATIO = 3
BUDGET_MIN_SECONDS = 60
# 单项挂住的上限：见文件头"单项挂住"。原因：该结束却没结束的项不是挂住就是性能退化（曾有测试桩的后台循环漏成孤儿，
# 整机变慢，一轮测试一等几十分钟），等下去只会掩盖它；并发时单独重跑一次也只是再等一个上限。
HANG_RATIO = 5
HANG_MIN_SECONDS = 600
HANG_MAX_SECONDS = 3600
HANG_NEW_SECONDS = 1800
HANG_ENV = 'GPUWIN_TEST_HANG_SECONDS'

# ---- 结果缓存 ----
# 缓存放在主工作树（经 git rev-parse --git-common-dir 找到，见 heavy.shared_root），各槽位与主工作树共用一份：同一份输入
# 在任一工作树 PASS 过，别的工作树直接沿用。文件在运行目录的上一级：tools/gc.py 只把 tmp/ci-host/ 的子目录当作一次运行，
# 这几个文件不参与回收。几个 host-ci.py 同时读写时经 CACHE_LOCK 轮流（文件锁），写时整份原子替换。
CACHE_FILE = 'tmp/ci-host/cache.json'
CACHE_SCHEMA = 1
# 每项上一次 PASS 的用时（单项用时预算的基准），与缓存分开存：不缓存的项（mesa、arch、拿不到版本行时）同样要记。
LAST_PASS_FILE = 'tmp/ci-host/last-pass.json'
CACHE_LOCK = 'tmp/ci-host/cache.lock'
# 读写一次只要毫秒级；等这么久还取不到锁，按读不出处理（宁可重跑），写明原因。
CACHE_LOCK_SECONDS = 60
# 可以缓存的类。mesa、arch 不缓存：它们的输入是整棵 mesa 树与构建目录里的产物，选测表只列出改动的那几个文件，展开
# 不出全部输入，按漏掉的输入缓存就是一次假 PASS；这两类只在构建目录存在时才有开销，增量构建自己也判断要不要重编。
CACHE_KINDS = ('check', 'compile', 'build', 'py', 'tool', 'host')
# 每一项的指纹里总有的文件：运行项的工具本身（选测表、判定与报告都写在本文件里），gw 的入口与它载入的公共库。
# 工具改了以后旧结果的判定口径可能变了，因此它们算作每一项的输入。
TOOL_SELF = ('tools/ci/host-ci.py', 'tools/gw.py', 'tools/gwlib/')
# check 一项读的文件：检查器本身、它读的基线与名单、它载入的库（tools/gwlib/ 由 TOOL_SELF 再算一遍，这里列出是因为 check
# 的判定完全由它们决定）。
CHECK_INPUTS = (DOC_LINT, 'tools/doc-lint-baseline.txt',
                'tools/board/long-tests.txt', 'tools/model-names.txt', 'tools/gwlib/')
# --analyze 时编译一项的判定另读已知告警表与存量基线。
ANALYZE_INPUTS = (ANALYZE_KNOWN, ANALYZE_BASELINE)
# 影响结果的环境变量，取本机实际读这些名字的地方（scripts、crit-*.sh 与出包的构建脚本）；值参与指纹，没设时写空串。
# GPUWIN_BASH 决定判据执行器的自测用哪个 Git Bash，GPUWIN_VCVARS64 决定编译器，GPUWIN_HOSTCL_REBUILD 让它全量重编，
# GPUWIN_SCCACHE 让主机自测经 sccache 编译。
FINGERPRINT_ENV = ('GPUWIN_BASH', 'GPUWIN_HOSTCL_REBUILD', 'GPUWIN_SCCACHE', 'GPUWIN_VCVARS64')
# 工具版本行探不到时写在指纹里的前缀：这时不缓存（见 cache_plan），不做假 PASS。
UNKNOWN_VERSION = 'unknown'

# 并发（run_items）：build 一类先依次跑完（后面的自测用到其中编出的程序）；其余分三路同时进行。
#   - 共用 test/out（主机自测的编译产物与 vcvars 缓存）的项排一条线依次运行：host、compile 两类，加上会编测试程序的
#     SERIAL_HOST_NAMES；
#   - 共用 mesa 构建目录、本身就用满全部核的增量编译排另一条线依次运行：mesa、arch 两类；
#   - 其余（py、tool、check，各用自己的临时目录）放进 --jobs 个并发位，缺省 JOBS：逻辑核数，最多 18（维护者定的上限；
#     大多数项是单线程的 pwsh、bash 与 python，两条线另占两个核）。
#   全部跑完之后，并发时失败的项单独再跑一次（这时没有别的项在跑），以这一次为准，报告写明两次的结果：并发引起的失败
#   由此显出来，不当作缺陷。--jobs 1 时照旧依次运行。
JOBS = min(18, os.cpu_count() or 1)
SERIAL_HOST = ('host', 'compile')
SERIAL_HOST_NAMES = ('test-tools',)
SERIAL_BUILD = ('mesa', 'arch')


@dataclass(frozen=True)
class ToolTest:
    name: str
    script: str
    prefixes: tuple
    args: tuple = ()
    leaf: str = ''
    exts: tuple = ()


@dataclass(frozen=True)
class PyTest:
    file: str
    prefixes: tuple


# 判据执行器的自测 test-crit-run.ps1 按节（-Part）分成几项，由 run_items 同时运行：每节各自起几十次 Git Bash，整份
# 依次跑完约 25 分钟。分组按各节单独运行的耗时（11 节同时运行、负载很高时实测：5、5b、5d 各约 12 分钟，5c 约 9 分钟，
# 1、1b、2、3 合计约 7 分钟，4、6、7 合计约 10 分钟；第 8 节（批量调用）与 4、6、7 同组）。各组的节号合起来正好是
# 脚本 $allParts 的全部，单测核对。
CRIT_PARTS = ('1,1b,2,3', '4,6,7,8', '5', '5b', '5c', '5d')
# 这些脚本与样例是判据执行器的输入：改任一份时各节都要重跑（各节都载入 crit-run.sh 与它的库），因此不按节细分——
# 按文件细分会在新增或移动一节时漏选，而结果缓存的指纹仍按这张表展开同一份清单。会话 1 的常驻代理（tools/board/lc/）
# 与装包动作读回用的 tools/install-resident.ps1 也在其中：单测在本机运行这两份，执行器上板时把它们放到开发板上。
CRIT_PREFIXES = (
    'tools/board/board-lock.sh', 'tools/board/crit-run.sh', 'tools/board/crit-board.sh', 'tools/board/crit-install.sh',
    'tools/board/crit-judge.sh', 'tools/board/crit-batch.ps1', 'tools/board/crit-klog.ps1', 'tools/board/reboot-wait.sh',
    'tools/board/lc/', 'tools/install-resident.ps1',
    'tools/board/examples/', 'tools/test/samples/crit/', 'tools/test/test-crit-judge.sh', 'tools/test/test-crit-run.ps1')

# 工具组拆分（拆分方案 v2：#48 kmtprobe、#107 kmtsmoke、#67 board-checks）要建的分文件按字面路径预登记在这几组里，
# 拆分时不用再改本表；文件还不存在时只是匹配不到。两个 kmt 工具直接或经 kmtprobe_abi.h 包含 KMT_ABI_HEADERS。
KMTPROBE_PARTS = ('tools/kmtprobe_priv.h', 'tools/kmtprobe_basic.c', 'tools/kmtprobe_alloc.c', 'tools/kmtprobe_seg.c',
                  'tools/kmtprobe_diag.c', 'tools/kmtprobe_disp.c')
KMTSMOKE_SOURCES = ('tools/kmtsmoke.c', 'tools/kmtsmoke_priv.h', 'tools/kmtsmoke_chain.c', 'tools/kmtsmoke_hang.c',
                    'tools/kmtsmoke_sched.c', 'tools/kmtsmoke_procs.c', 'tools/kmtsmoke_va.c', 'tools/kmtsmoke_power.c')
KMT_ABI_HEADERS = ('driver/rk3588gpu_wddm.h', 'driver/rk3588gpu_wddm_disp.h', 'driver/rk3588gpu_wddm_video.h',
                   'driver/rk3588gpu_uapi.h')
BOARD_CHECKS_LIBS = ('tools/ci/lib/board-checks.ps1', 'tools/ci/lib/board-checks-spec.ps1',
                     'tools/ci/lib/board-checks-judge.ps1', 'tools/ci/lib/board-checks-plan.ps1')

# 工具自测（tool）：路径前缀以 / 结尾的是目录，其余按整个路径比较。
TOOL_TESTS = (
    ToolTest('test-env-dedup', 'tools/test/test-env-dedup.ps1', ('tools/env-dedup.ps1', 'tools/test/test-env-dedup.ps1')),
    # 开发板判据的运行器与判定库；改任何一份判据文件时也运行，核对它能读入、文档号在模块注册表里
    ToolTest('test-board-run', 'tools/test/test-board-run.ps1', (
        'tools/ci/board-run.ps1', 'tools/ci/lib/', 'tools/ci/test/', 'tools/test/test-board-run.ps1',
        'tools/test/cases/board-run/'),
        leaf='board-checks.psd1'),
    # 运行器的执行层：板上代理、发给开发板的命令序列与板锁，经假开发板在电脑上运行
    ToolTest('test-board-exec', 'tools/test/test-board-exec.ps1', (
        'tools/ci/board-run.ps1', 'tools/ci/lib/', 'tools/ci/test/', 'tools/board/board-agent.ps1',
        'tools/test/test-board-exec.ps1', 'tools/test/cases/board-exec/')),
    # 判据文件里交给 PowerShell 的命令能否解析（pwsh 7；写给 powershell.exe 的另交本机 Windows PowerShell 5.1）、判据
    # 正则是否只用 ASCII（936 代码页的系统上非 ASCII 经步骤包装往返会坏），不执行任何步骤：判据按判定库的
    # Import-BoardSpec 读入（它另从 tools/build.ps1 取 Parts 与 Package 的名字表），步骤脚本按执行层的 Get-BoardStepVars、
    # New-BoardStepScript 生成；两份库载入时点源 kernel-faults.ps1 与 probe-err.ps1。改任一份判据文件（leaf）或这几份
    # 文件时运行；约 20 秒。两份库按目录登记：tools/ci/lib/ 下只有这两份库和从它们拆出的分文件。
    ToolTest('test-board-commands', 'tools/test/test-board-commands.ps1', (
        'tools/ci/lib/', 'tools/lib/kernel-faults.ps1', 'tools/lib/probe-err.ps1', 'tools/build.ps1',
        'tools/test/test-board-commands.ps1'),
        leaf='board-checks.psd1'),
    # 切片 INS-ACPI-GPU:audio-dep 的 devices 一步的回归自测（tools/ci/test/ 下，电脑上运行，约 1 秒）：读
    # docs/install/acpi/gpu-node/board-checks.psd1 的命令原文与判定正则。改这份切片时运行它；board-checks.psd1
    # 一改，test-board-run 另按 -SpecsOnly 校验全部切片，两项各管一段。
    ToolTest('test-acpi-audio-dep', 'tools/ci/test/test-acpi-audio-dep.ps1', (
        'docs/install/acpi/gpu-node/board-checks.psd1', 'tools/ci/test/test-acpi-audio-dep.ps1')),
    # 切片 VID-D12V-QUE:worker-default 与 worker-probe 的拆除判据的回归自测（tools/ci/test/ 下，电脑上运行，约 2 秒）：
    # 把开发板实测的建成行与拆除行（20 条解码、16 条编码、10 条视频处理队列；36 行 worker_queue=1、10 行 worker_queue=0）
    # 交判据判，另核视频处理的组一条也没有、丢一条 W 专用队列、一行 companion=0 三种情形。判据按两类队列计时这一段判
    # FAIL（{#vgroup}=46 对 36），所以它同时是那一次读数在电脑上的复现。改这份判据时运行它；board-checks.psd1 一改，
    # test-board-run 另按 -SpecsOnly 校验全部切片，两项各管一段。
    ToolTest('test-vid-que-teardown', 'tools/ci/test/test-vid-que-teardown.ps1', (
        'docs/video/d3d12-video/queue/board-checks.psd1', 'tools/ci/test/test-vid-que-teardown.ps1')),
    # 切片 DSP-SCAN-PORT0:handback-fail 的失败注入判据的回归自测（tools/ci/test/ 下，电脑上运行，约 2 秒）：把驱动
    # （device.c 的 armed 行、dispout_core.c 的注入行与失败分支的 E 行）写出的样子交判据判，核 inject 与 failed 两行
    # 各自命中一次、各不命中一次，开机闸门（上一次开机留下的值不装上）与“注入装上却没被用掉”两支，以及 From= 与
    # 步骤名、Parameters + Restart = gpu-device 的开关。改这份判据时运行它；board-checks.psd1 一改，test-board-run
    # 另按 -SpecsOnly 校验全部切片，两项各管一段。
    ToolTest('test-port0-handback-fail', 'tools/ci/test/test-port0-handback-fail.ps1', (
        'docs/display/scanout/port0-takeover/board-checks.psd1', 'tools/ci/test/test-port0-handback-fail.ps1')),
    # 切片 D12-LAYR-ON12:d9on12-groups 的桌面合成前提与 VID-ENG-RST:slow-reset-decode 的收尾重启的回归自测（tools/ci/test/
    # 下，电脑上运行，约 2 秒）：把 d3d9probe 2.17 -tri 写出的样子交判据判，核合成没在工作（tri_screen_pre live=0，即
    # 2026-12-26 开发板实测那一次的读数）时 -tri 判 INVALID 而不是 FAIL、合成正常而帧没上屏时照旧 FAIL、旧探针没有这一行
    # 时判 INVALID，以及 slow-reset-decode 末步是带 Finally 的 restart-gpu（手动整卡慢复位会留下 dwm 的死组，直到重启 GPU
    # 设备）。改这两份判据时运行它；board-checks.psd1 一改，test-board-run 另按 -SpecsOnly 校验全部切片，两项各管一段。
    ToolTest('test-d9on12-tri-premise', 'tools/ci/test/test-d9on12-tri-premise.ps1', (
        'docs/d3d12/system-layers/on12/board-checks.psd1', 'docs/video/engine/engine-reset/board-checks.psd1',
        'tools/ci/test/test-d9on12-tri-premise.ps1')),
    # 切片 KMD-SCH-PRMT:preempt-load 与 :preempt-mid 的判据的回归自测（tools/ci/test/ 下，电脑上运行，约 3 秒）：
    # 上一次上板那一次的读数（窗口里没有负载的行）交判据判，四条与两条新判据都判红；按每一步 klog 数出来的读数三条判绿；
    # 诊断行按 driver/submit.c 的原文判（第一处 %llu 没有括号，带括号的旧正则匹配不上，锁住这一处修的只是判据）；
    # preempt-mid 有/没有抢占请求两种读数；两份 scan、mark 与 spin 的步骤脚本都能解析。改这两片时运行它。
    ToolTest('test-prmt-preempt-load', 'tools/ci/test/test-prmt-preempt-load.ps1', (
        'docs/kmd/scheduling/preemption/board-checks.psd1', 'tools/ci/test/test-prmt-preempt-load.ps1')),
    # 切片 KMD-RCV-TDR:softreset-fail-hard-reset 与 KMD-RCV-ENG:last-aborted 的 TdrDelay 前提读数的回归自测（tools/ci/test/
    # 下，电脑上运行，约 4 秒）：电脑侧程序 tools/host/tdr-quiet.ps1 读三份开发板实测内核日志（12-25 tdr=1 2037 ms、12-26
    # tdr=0 968 ms、last-aborted tdr=1 2052 ms）与几份构造的日志，经运行器的 host-run 跑一次，再把读数交两片的判据判：
    # 前提成立照常判，tdr=0 且 maxgap_ms < 2000 只判 INVALID 不判 FAIL。改这两片、这支程序或它的登记表时运行它。
    ToolTest('test-tdr-quiet', 'tools/ci/test/test-tdr-quiet.ps1', (
        'docs/kmd/recovery/tdr/board-checks.psd1', 'docs/kmd/recovery/engine-reset/board-checks.psd1',
        'tools/host/tdr-quiet.ps1', 'tools/host/registry.psd1', 'tools/ci/test/test-tdr-quiet.ps1',
        'tools/ci/test/fixture/kmd-tdrq/')),
    ToolTest('test-kernel-faults', 'tools/test/test-kernel-faults.ps1', (
        'tools/lib/kernel-faults.ps1', 'tools/test/test-kernel-faults.ps1')),
    # 内核日志判法库 kernel-faults.ps1 的调用方：改库时连同各调用方的自测一起运行
    ToolTest('capture-check -SelfTest', 'tools/board/capture-check.ps1', (
        'tools/lib/kernel-faults.ps1', 'tools/board/capture-check.ps1'), args=('-SelfTest',)),
    ToolTest('test-d9-apps', 'tools/test/test-d9-apps.ps1', (
        'tools/lib/kernel-faults.ps1', 'tools/lib/kernel-log-segment.ps1', 'tools/board/d9-apps.ps1',
        'tools/test/test-d9-apps.ps1')),
    ToolTest('test-d11-apps', 'tools/test/test-d11-apps.ps1', (
        'tools/lib/kernel-faults.ps1', 'tools/lib/kernel-log-segment.ps1', 'tools/board/d11-apps.ps1',
        'tools/test/test-d11-apps.ps1')),
    ToolTest('test-d12-apps', 'tools/test/test-d12-apps.ps1', (
        'tools/lib/kernel-faults.ps1', 'tools/lib/kernel-log-segment.ps1', 'tools/board/d12-apps.ps1',
        'tools/test/test-d12-apps.ps1')),
    ToolTest('test-display-topo', 'tools/test/test-display-topo.ps1', (
        'tools/board/display-topo.ps1', 'tools/test/test-display-topo.ps1')),
    # 显示模式脚本的纯函数：隔行的帧频键与预检、目标时序（含 VESA DMT 的 1360x768@60）、读回判定、
    # 参数互斥与结果行的目标模式读回；输入含开发板实测的两条路径结构
    ToolTest('test-display-mode', 'tools/test/test-display-mode.ps1', (
        'tools/board/display-mode.ps1', 'tools/test/test-display-mode.ps1')),
    # 认接法脚本的纯函数：ADV、KLOG 与 ROUTE 行，输入含开发板实测的一种接法与对调的一种
    ToolTest('test-display-route', 'tools/test/test-display-route.ps1', (
        'tools/board/display-route.ps1', 'tools/test/test-display-route.ps1')),
    # 自测读组表与文件表、取运行器的参数块做替身、核 run-stage2-t4b.ps1 的 D3D12 轮参数函数，这几份一并列入
    ToolTest('test-d12-regress', 'tools/test/test-d12-regress.ps1', (
        'tools/board/d12-regress.ps1', 'tools/board/d12-regress-groups.psd1', 'tools/board/d12-regress-files.psd1',
        'tools/vkd3d/run-vkd3d-tests.ps1', 'tools/run-stage2-t4b.ps1', 'tools/test/test-d12-regress.ps1')),
    ToolTest('test-perf-bench', 'tools/test/test-perf-bench.ps1', (
        'tools/lib/kernel-faults.ps1', 'tools/board/perf-bench.ps1', 'tools/perf/pack-perf-kit.ps1',
        'tools/test/test-perf-bench.ps1')),
    # 另运行 out\kmtprobe\kmtprobe-x64.exe 的用法错路径：kmtprobe 的源文件改动时排在 build-kmtprobe 之后运行。
    # 另运行 out\kmtsmoke\kmtsmoke-x64.exe 的计划与自测入口（程序不在时跳过）：kmtsmoke 的源文件改动时排在
    # build-kmtsmoke 之后运行。tools/test/cases/tools/ 与 samples/uninstall/ 是本脚本拆出的用例文件与样本（拆分方案 v2 #3）。
    # pwsh-file-inproc.ps1 是它载入的运行器；test/data/board/20261027-pkg0034/ 是它读的两份板上原文（常驻升级的
    # 安装日志与回归日志）。单独运行时它另调用 test-components.ps1 与 test-crit-run.ps1；这里给 -NoNested 不调用：那两份
    # 各有一行，按各自的改动选中，同一轮不跑两遍（test-crit-run.ps1 一遍约 25 分钟）。
    # .ps1 写法的整树扫描不在本项，见下一项 test-ps1-lint。
    ToolTest('test-tools', 'tools/test/test-tools.ps1', (
        'tools/gpudiag.ps1', 'tools/uninstall-gpu.ps1', 'tools/hrxdiag.ps1', 'tools/usbcdiag.ps1',
        'tools/run-stage0.ps1', 'tools/test/mock-ioctl.ps1', 'tools/test/pwsh-file-inproc.ps1',
        'tools/test/test-tools.ps1', 'tools/kmtprobe.c', 'tools/kmtprobe_abi.h', 'mesa/tests/common/probe_result.h',
        'test/data/board/20261027-pkg0034/', 'tools/test/cases/tools/', 'tools/test/samples/uninstall/',
        *KMTPROBE_PARTS, *KMTSMOKE_SOURCES), args=('-NoNested',)),
    # 整树扫描 tools\*.ps1、tools\test\*.ps1 与 tools\test\cases\ 下各层 .ps1 的写法；只对 tools/ 下的 .ps1/.psm1 触发，
    # 改 .py/.sh/.txt 不误跑。
    ToolTest('test-ps1-lint', 'tools/test/test-ps1-lint.ps1', ('tools/',), exts=('.ps1', '.psm1')),
    # 按组件装包的纯函数：组件表与内容标识取自 build.ps1 的语法树，装包判定取自 install-resident.ps1
    ToolTest('test-components', 'tools/test/test-components.ps1', (
        'tools/build.ps1', 'tools/install-resident.ps1', 'tools/test/test-components.ps1')),
    # 日志目录的访问控制表与 LiveLog 的读回判据：函数从 install-gpu.ps1 的语法树取出后运行（点源它会走主流程、要有管理员）；
    # install-resident.ps1 给 install-gpu 的 -PackageVerified、-LogAclDone 两个标志也在这里核
    ToolTest('test-log-acl', 'tools/test/test-log-acl.ps1', (
        'tools/install-gpu.ps1', 'tools/install-resident.ps1', 'tools/test/test-log-acl.ps1')),
    # 判据执行器 crit-run.sh（上板安装用它）与它载入的库、样例、判定函数的主机自测 test-crit-judge.sh 与
    # 假开发板；按节分成几项（CRIT_PARTS）。Git Bash 由该自测自己找（GPUWIN_BASH，没有时从 git --exec-path 上溯），
    # 从 PowerShell 与从 Git Bash 启动本脚本都找得到。
    *(ToolTest(f'test-crit-run -Part {p}', 'tools/test/test-crit-run.ps1', CRIT_PREFIXES, args=('-Part', p))
      for p in CRIT_PARTS),
    # crit-klog.ps1 的文件 ID 三分法与开机边界纯函数、-Log 指向临时目录的 -Boot 行为；约 10 秒
    ToolTest('test-crit-klog', 'tools/test/test-crit-klog.ps1', (
        'tools/board/crit-klog.ps1', 'tools/test/test-crit-klog.ps1')),
    ToolTest('test-pix-capture', 'tools/test/test-pix-capture.ps1', (
        'tools/board/pix-capture.ps1', 'tools/test/test-pix-capture.ps1')),
    # HDMI 输入的开发板判据脚本：hrxdiag 两行、signal、驱动日志与 wasrec 的解析，阈值与 plug 的用时统计；约 3 秒
    ToolTest('test-hrx-check', 'tools/test/test-hrx-check.ps1', (
        'tools/board/hrx-check.ps1', 'tools/test/test-hrx-check.ps1')),
    ToolTest('test-test-select', 'tools/test/test-test-select.ps1', (
        'tools/lib/test-select.ps1', 'tools/test/test-test-select.ps1')),
    ToolTest('test-vid-apps', 'tools/test/test-vid-apps.ps1', ('tools/board/vid-apps.ps1', 'tools/test/test-vid-apps.ps1')),
    ToolTest('test-vid-regress', 'tools/test/test-vid-regress.ps1', (
        'tools/board/vid-regress.ps1', 'tools/test/test-vid-regress.ps1')),
    # 虚拟化脚本：板上的 hv-boot、virt-probe 与 tools/virt/ 下建来宾、来宾里运行的脚本；样例在 tools/test/virt/。约 110 秒
    ToolTest('test-virt', 'tools/test/test-virt.ps1', (
        'tools/board/hv-boot.ps1', 'tools/board/virt-probe.ps1', 'tools/virt/', 'tools/test/virt/',
        'tools/test/test-virt.ps1')),
    # wsl-probe.ps1 的解析与 install-panvk-linux.ps1 -DryRun 的命令，样例在 tools/test/wsl/ 与 tools/test/virt/guest-vm/
    ToolTest('test-wsl', 'tools/test/test-wsl.ps1', (
        'tools/wsl/wsl-probe.ps1', 'tools/wsl/install-panvk-linux.ps1', 'tools/test/wsl/', 'tools/test/virt/guest-vm/',
        'tools/test/test-wsl.ps1')),
    # run-changed.ps1 的选择取自本文件，改本文件时它的自测一起运行
    ToolTest('test-run-changed', 'tools/test/test-run-changed.ps1', (
        'test/run-changed.ps1', 'tools/doc-lint.py', 'tools/ci/host-ci.py', 'tools/test/test-run-changed.ps1')),
    # 差量同步回收板上旧包时运行 gc.py --board 生成的脚本
    ToolTest('test_sync_install', 'tools/test/test_sync_install.ps1', (
        'tools/board/sync-pkg.ps1', 'tools/install-resident.ps1', 'tools/gc.py', 'tools/test/test_sync_install.ps1')),
    # 下面三份在各自工具目录的 test/ 下，输入都在仓库里，本机实测不依赖仓库外的文件也能通过：HLK 脚本（约 30 秒，
    # 另读 tools/test/samples/hlk-r0/）、CodeQL 汇总的纯函数（约 1 秒，载入 tools/lib/test-select.ps1）、vkd3d 运行器
    # （约 30 秒；仓库外的 vkd3d 构建产物不在时那几条核对写 INFO 跳过）
    ToolTest('test-hlk', 'tools/hlk/test/run-tests.ps1', ('tools/hlk/', 'tools/test/samples/hlk-r0/')),
    ToolTest('test-sa', 'tools/sa/test/run-tests.ps1', ('tools/sa/', 'tools/lib/test-select.ps1')),
    ToolTest('test-vkd3d', 'tools/vkd3d/test/run-tests.ps1', ('tools/vkd3d/',)),
    # 一致性运行工具：生成脚本、比较脚本与运行器的自测，输入都在仓库里；改 tools/vconf/ 下任一文件时选中它
    ToolTest('test-vconf', 'tools/vconf/test/run-tests.ps1', ('tools/vconf/',)),
)

# 不作为一项运行的测试与原因。单测核对 tools/test/ 下每份测试要么是 TOOL_TESTS 的脚本、PY_TESTS 的单测，要么在本表里，
# 新加的测试漏登记时单测失败；各工具目录 test/ 下的自测入口同样登记在 TOOL_TESTS 或本表。
TOOL_TESTS_EXCLUDED = {
    'tools/test/test-recover.sh': 'runs under WSL (wsl -d Ubuntu-24.04 -- sh ...) on a fake /workspace tree and needs '
                                  'acpi/out/ACPITABL.DAT built by tools/build-ssdt.ps1',
    'tools/test/test-crit-judge.sh': 'run by tools/test/test-crit-run.ps1, whose prefixes list it',
    'tools/test/test-crit-hrx.sh': 'not a test: the driver that turns the sig segment of samples/crit/hrx1.crit into a '
                                   'crit-judge.py request, run by section 4 of tools/test/test-crit-run.ps1, which '
                                   'compares its output with samples/crit/hrx1-judge-expected.txt',
    'tools/cts/test/run-tests.ps1': 'reads the mesa tree <worktree>/mesa/src/mesa-26.0.8 (only the main worktree has '
                                    'one) and tools-dl/vk-gl-cts outside the repository; in a slot it fails at '
                                    '"baseline: file panfrost-g610-fails.txt"',
    'tools/webcts/test/run-tests.ps1': 'needs a WebGL CTS kit directory under tools-dl/web-cts-kit/ outside the '
                                       'repository (the default is set in that script, -Kit picks another; check '
                                       '"kit: __list-1.0.4.json and __list-2.0.1.json present")',
}

# 编译检查（build）：同一张表的写法；选中的项排在 host 与 tool 之前，后面的自测用到其中编出的程序（kmtprobe、kmtsmoke）。
BUILD_CHECKS = (
    # 探针统一的 RESULT 末行由 probe_result.h 定义，kmtprobe.c 包含它
    ToolTest('build-kmtprobe -Arch x64', 'tools/build-kmtprobe.ps1', (
        'tools/kmtprobe.c', 'tools/kmtprobe_abi.h', 'mesa/tests/common/probe_result.h', 'tools/build-kmtprobe.ps1',
        *KMTPROBE_PARTS, *KMT_ABI_HEADERS), args=('-Arch', 'x64')),
    # 提交链冒烟工具 kmtsmoke 的 x64 目标（test-tools 运行它的计划与自测入口）
    ToolTest('build-kmtsmoke -Arch x64', 'tools/build-kmtsmoke.ps1', (
        *KMTSMOKE_SOURCES, 'tools/build-kmtsmoke.ps1', *KMT_ABI_HEADERS), args=('-Arch', 'x64')),
    # 按 x64、ARM64 编译核对驱动 ioctl 头文件的结构布局：查的是编进包的驱动源文件而不是工具脚本，归编译检查，出包自测也运行
    ToolTest('check-abi', 'tools/check-abi.ps1', (
        'tools/gpudiag.ps1', 'tools/check-abi.ps1', 'driver/rk3588gpu_ioctl.h', 'driver/rk3588gpu_wddm.h',
        'driver/rk3588gpu_wddm_disp.h', 'driver/rk3588gpu_wddm_video.h', 'idd/idd_vmon_policy.h')),
)

# 主机自测另记的依赖：拆分之后脚本正文可能不再写出这两份文件名，原文件仍归各自的脚本。
HOST_EXTRA = {
    'run-core.ps1': ('test/hosttest_core.c',),
    'run-disp.ps1': ('test/hosttest_disp.c',),
}

# 脚本按目录取、正文不写文件名的源文件：run-kshim.ps1 用 Get-ChildItem 取 driver\ 下全部 .c 链接（Omit 列出改由测试
# 给桩的那几个），驱动头由这些 .c 逐层包含；common\ 下的纯头由这些 .c 包含。这几个通配同时是选中条件与结果缓存的输入
# （改动 driver\ 下的 .c 或 .h、common\ 下的 .h 时选中内核垫片测试），两处取自同一张表——只在一处写就会出现"选中了但
# 指纹里没有这个文件"的假 PASS。
DIRECTORY_SOURCES = {
    'run-kshim.ps1': (('driver', '*.c'), ('driver', '*.h'), ('common', '*.h')),
}

# Python 单测（py）：tools/test/<file>，以 python -I -m unittest discover -s tools/test -p <file> 运行。
PY_TESTS = (
    # gw.py 的子命令表与 quick.py 的选测（quick.py 经 import ci.host-ci 取改动文件）
    PyTest('test_gw_new.py', ('tools/gw.py', 'tools/gwlib/', 'tools/new-doc.py', 'docs/project/templates/',
                              'tools/quick.py', 'tools/ci/host-ci.py')),
    PyTest('test_doc_lint.py', ('tools/doc-lint.py', 'tools/gwlib/', 'tools/hooks/', 'tools/test/_t36_fixtures.py')),
    # 提交规则与钩子；开发侧的分支分配（gwlib/slots.py 的 open_branches）与合并工具在单测里经真实的钩子提交，改这两个工具时一并核
    PyTest('test_hooks.py', ('tools/commit-rules.py', 'tools/model-names.txt', 'tools/hooks/', 'tools/gwlib/',
                             'tools/gwlib/slots.py', 'tools/merge-batch.py', 'tools/test/_t36_fixtures.py')),
    # 开发侧的数据库：建表语句、连接与事务、操作表、认身份与槽位的 git 原语（gwlib 整个登记：ops.py 另导入 registry、schemas）
    PyTest('test_db.py', ('tools/gwlib/',)),
    # 开发侧的流程命令：work.py、wave.py、快验认槽位（quick.py，经 import ci.host-ci 取改动文件）、合并工具（merge-batch.py）、
    # 开发流程用的两份模板；gwlib 整个登记（work.py 导入 registry，quick.py、merge-batch.py 导入 heavy、schemas）
    PyTest('test_work.py', ('tools/work.py', 'tools/wave.py', 'tools/quick.py', 'tools/merge-batch.py',
                            'tools/ci/host-ci.py', 'tools/gwlib/', 'tools/board/long-tests.txt',
                            'docs/project/templates/dispatch.md', 'docs/project/templates/handback.md')),
    # 开发流程端到端走一遍：从登记到完成、返工后重新回归与重新提交，队列用假后端（tools/test/_queue_fakes.py）；gwlib 同上整个登记
    PyTest('test_flow.py', ('tools/work.py', 'tools/wave.py', 'tools/greenq.py', 'tools/status.py', 'tools/merge-batch.py',
                            'tools/gwlib/', 'tools/board/long-tests.txt', 'tools/test/_queue_fakes.py',
                            'docs/project/templates/')),
    # 开发侧的状态总览；status.tool 按文件载入真的 wave.py（它导入 work.py），单测核对载入的是 tools/ 下的那一份
    PyTest('test_status.py', ('tools/status.py', 'tools/now-template.html', 'tools/gwlib/', 'tools/wave.py',
                              'tools/work.py')),
    PyTest('test_codeidx.py', ('tools/code-index.py', 'tools/codeidx/', 'tools/test/fixture/codeidx/',
                               'tools/gwlib/cpu.py')),
    # 采集图判读 linkr-pix.py：用例按 pytest 写（tmp_path 夹具），见下方 _EXTRA_XDIST_PY 经 pytest 运行
    PyTest('test_linkr_pix.py', ('tools/board/linkr-pix.py',)),
    # 合流后拼上板计划只拼本次合入的单
    PyTest('test_merge_compose.py', ('tools/merge-batch.py', 'tools/board/compose-batch.py',
                                     'tools/test/_t36_fixtures.py')),
    # 合流一并合同名 mesa 分支（git 环境变量取 gwlib/common.py 的 REPO_ENV）
    PyTest('test_merge_mesa.py', ('tools/merge-batch.py', 'tools/gwlib/common.py', 'tools/test/_t36_fixtures.py')),
    PyTest('test_gc.py', ('tools/gc.py', ABI_LIST, 'tools/test/_queue_db.py', 'tools/greenq.py', 'tools/gwlib/')),
    PyTest('test_privacy_scan.py', ('tools/release/privacy-scan.py',)),
    # dispout_calc.c 原型生成器：夹具核解析、多源、排除 dispout_wb.h、--check 与重复定义。另有一条按真实的树跑 --check：
    # 生成器的输入（定义源、排除表）与输出改动时都选中它；以后新增 driver/dispout_calc_*.c 时把新文件补进这一行（前缀按
    # 整个路径比较，不认通配）
    PyTest('test_gen_disp_calc_decls.py', ('tools/gen-disp-calc-decls.py', 'driver/dispout_calc.c',
                                           'driver/dispout_calc.h', 'driver/dispout_calc_decls.h',
                                           'driver/dispout_wb.h')),
    # build-batch.py 读 mesa/tests/build-tests.ps1 的程序表，单测也按真实的这份核对
    PyTest('test_build_batch.py', ('tools/pkg/', 'tools/build.ps1', 'mesa/tests/build-tests.ps1',
                                   'tools/test/_git_template.py')),
    # 测试程序表的 InputDirs 是否写全：新增跨程序目录的 #include、改程序表或 build-batch.py 的解析时都要核
    PyTest('test_probe_includes.py', ('mesa/tests/', 'tools/pkg/build-batch.py')),
    # 按切片拼上板计划：切片目录从运行器现读（board-run.ps1 与它的库），出包参数取 build-batch.py
    PyTest('test_compose.py', ('tools/board/compose-batch.py', 'tools/ci/board-run.ps1', *BOARD_CHECKS_LIBS,
                               'tools/pkg/build-batch.py')),
    # 开发板请求队列单测：队列进程、出包前的放行判断、数据库夹具与假后端，以及单测读的真板锁脚本与 find_git_bash
    PyTest('test_greenq.py', ('tools/gwlib/', 'tools/greenq.py', 'tools/board/compose-batch.py',
                              'tools/ci/board-run.ps1', *BOARD_CHECKS_LIBS, 'tools/test/_queue_db.py',
                              'tools/test/_queue_fakes.py', 'tools/test/_t36_fixtures.py', 'tools/gc.py',
                              'tools/board/long-tests.txt', 'tools/board/board-lock.sh', 'tools/pkg/build-batch.py')),
    # 被测的四个脚本与 run-changed.ps1，加上单测导入或读取的真实输入：已知告警表、gwlib、gc.py、doc-lint.py（check 一类的
    # 范围）、build.ps1 的组件表、build-batch.py（组件映射与 find_git_bash）、build-total.sh（构建档的命令）、
    # abi-headers.txt、compose-batch.py（L3 合流）、crit-*.sh（board install）、board-run.ps1 与它的库（切片目录）、
    # 问题单模板与 ARCHITECTURE.md（建单）、断言了内容的主机自测脚本与源文件。test/ 下其余脚本与源文件只经整体映射
    # 读入，改它们时选中各自的主机自测，不连带本单测（约 120 秒）。
    PyTest('test_static_gates.py', (STATIC_GATES, UNREF_KNOWN, CCN_BASELINE)),
    PyTest('test_host_ci.py', ('tools/ci/host-ci.py', ANALYZE_KNOWN, ANALYZE_BASELINE, 'tools/merge-batch.py',
                               'tools/gw.py',
                               'test/run-changed.ps1', 'tools/gwlib/', 'tools/gc.py', DOC_LINT,
                               'tools/build.ps1', BUILD_BATCH, 'tools/pkg/build-total.sh', ABI_LIST,
                               'tools/board/compose-batch.py', 'tools/board/crit-run.sh', 'tools/board/crit-judge.sh',
                               'tools/board/crit-board.sh', 'tools/board/crit-install.sh', 'tools/ci/board-run.ps1',
                               *BOARD_CHECKS_LIBS, 'docs/project/templates/', 'test/run.ps1',
                               'test/run-core.ps1', 'test/run-rga3-oracle.ps1',
                               'test/rga3_oracle/extract_ref.py', 'test/run-usbc.ps1', 'test/run-regpeek.ps1',
                               'test/run-hrx.ps1', 'test/run-kshim.ps1', 'tools/test/fixture/host-ci/',
                               'tools/test/_git_template.py')),
    # 看屏台：网页、状态机与流程核对；真实输入是 tools/test/samples/lc/ 下的场次流程
    PyTest('test_lc.py', ('tools/board/lc/', 'tools/test/samples/lc/')),
    # 全机名额与目录锁、慢测拒绝：被测的 heavy.py、它的 PowerShell 入口与出包脚本的接法，慢测名单与判法；单测核对名单里
    # 每份文件都接入了判法，这几份文件因此也是它的输入（名单增减时同步这里，单测核对两处一致）
    PyTest('test_heavy.py', ('tools/gwlib/heavy.py', 'tools/kd-run.py', 'tools/gwlib/common.py', 'tools/gwlib/cpu.py',
                             'tools/lib/build-dir-lock.ps1',
                             'tools/lib/cpu-affinity.ps1',
                             'tools/pkg/build-total.sh', 'tools/test/_slow_guard.py', SLOW_TABLE,
                             'tools/test/test_greenq.py', 'tools/test/test_host_ci.py', 'tools/test/test_build_batch.py',
                             'tools/test/test_work.py',
                             'tools/test/test-crit-run.ps1', 'tools/test/test-tools.ps1',
                             'tools/test/test-board-exec.ps1', 'tools/test/test_sync_install.ps1',
                             'tools/test/test-board-run.ps1')),
)

# 组件（tools/build.ps1 的组件表）-> x64 构建目录里的 meson 套件。套件的划分见 docs/testing/host/mesa-unit/suites.md；
# d3d10umd 是五个 d3d10umd-* 的并集，d3d12 是全部 d3d12-*。mesa_item 先用 tools/pkg/build-batch.py 的 dirty_components
# 把改动的文件换成组件，再按本表换成套件、取并集。共享契约头（tools/pkg/abi-headers.txt 列出的 driver/ 文件）与
# 这份清单本身都属于下表全部五个组件，改其中任一文件即运行五个组件的套件并集。
# offline-compile 经 PanVK 的建管线入口编真实着色器，只登记在这一个套件名下（--suite panvk 不含它）。列它的是
# 产物里有 PanVK 管线编译的两个组件：umd-vk-gl（vulkan_panfrost.dll）与 umd-d3d12（与前者同由 mesa/build.ps1 的
# PanVK 主档编出，rk3588gpu_umd12.dll 静态链接 PanVK，管线经它编译）。hmft 虽也由 mesa/build.ps1 编，它的档不编
# Vulkan 驱动；umd-d3d、umd-cl 的产物是 gallium 前端与 gallium 驱动，不走 PanVK 的建管线入口。
# 没有列出的组件（kmd、probes 等）没有 x64 meson 套件，报告里写一条说明。
COMPONENT_SUITES = {
    'umd-d3d': ('d3d10umd', 'kmod', 'rkvcore'),
    'umd-d3d12': ('d3d12', 'kmod', 'rkvcore', 'offline-compile'),
    'umd-vk-gl': ('panvk', 'offline-compile', 'pan-gallium', 'kmod'),
    'umd-cl': ('pan-gallium', 'kmod'),
    'hmft': ('rkvcore', 'rkvenc', 'd3d12-video'),
}

# 只能在 mesa/build.ps1 -Tests 那一档里编的套件：d3d10umd 前端的单测要 -Dgallium-d3d10umd=true，gallium panfrost 的单测
# 要 gallium-drivers 含 panfrost。-D3d12 的 x64 目录两项都没有，这两类测试在它里面根本没登记（meson 不会把没登记的
# 测试算成通过），所以它们另走一个构建目录、另成一项。
TESTS_SUITES = ('d3d10umd', 'pan-gallium')
# 这一档的构建目录名：槽位 <x>-tests-x64，主工作树 mesa/build/tests-x64（mesa/build.ps1 -Tests 的缺省）。

# ---- 多架构增量编译（arch） ----
ARCHES = ('arm64', 'x64', 'x86')


# 构建目录存的路径类选项 -> (本工作树里的期望位置, 存空串时 mesa 取的缺省：相对源码目录的路径，None 表示没有缺省)。
# 缺省照 mesa 源码树根 meson.build 的写法：契约头取 ../../../driver，头替身取 ../../winshim；预编译产物目录为空时
# libpan 不用预编译产物。构建脚本按自身所在的工作树取前两列（mesa/build.ps1 的 $Pregen、$WinshimDir 与
# -DriverDir），存的值与之不同时改写（mesa/build.ps1）或不改写而照旧编（x4-panfrost.ps1），两样都不能在别人的目录上做。
PATH_OPTIONS = {
    'rk3588gpu-driver-dir': (('driver',), ('..', '..', '..', 'driver')),
    'pan-precomp-dir': (('mesa', 'pregen'), None),
    'panthor-win-shim-dir': (('mesa', 'winshim'), ('..', '..', 'winshim')),
}
_ALL_PATH_OPTIONS = tuple(PATH_OPTIONS)
# 改法里 -Clean 的后果，写进 SKIP 的原因：mesa/build.ps1 与 x4-panfrost.ps1 的 -Clean 是 meson setup --wipe，清空构建
# 目录里的全部内容；build-opencl.ps1 的 -Clean 删掉整个构建目录（不用 --wipe 的原因见该脚本）。之后都全量编译。
CLEAN_WIPES = '-Clean runs meson setup --wipe, which empties the directory, and the next build recompiles all of it'
CLEAN_DELETES = '-Clean deletes the whole directory, which is then configured again and recompiled from scratch'


@dataclass(frozen=True)
class Profile:
    script: str
    args: tuple = ()
    arches: tuple = ARCHES
    main_dir: str = ''        # 主工作树里的构建目录名（脚本缺省的 build\<名>），{arch} 换成架构
    target: str = ''          # 只编这些目标（mesa/build.ps1 -Target，空格分隔）；空串时整编构建目录
    path_opts: tuple = _ALL_PATH_OPTIONS   # 这一档的构建用到的路径类选项，运行前逐个核对归属（PATH_OPTIONS）
    arch_args: tuple = ()     # (架构, (另加的参数…)) …
    clean: str = CLEAN_WIPES  # 改法里 -Clean 的后果


TESTS_PROFILE = Profile('mesa/build.ps1', ('-Tests',), arches=('x64',), main_dir='tests-{arch}')


# 构建档 -> 命令。档名是槽位构建目录 <槽位>-<档>-<架构> 的中间一段；脚本、开关与各档编哪些架构照
# tools/pkg/build-total.sh 的 arch_line（x86 的 Vulkan 实体由 d3d 档编出，vk 档不编 x86）。与出包不同的三处：
# 不传 -NoTests（开发用的构建目录存 build-tests=true，传了会改这一项、引起整片重编）；不传 -DriverDir（运行前已核对
# 存的值就是本工作树的 driver/，传了在别的目录上会引起改写）；d12、vk 两档用 -Target 只编驱动产物，单测程序归 mesa
# 一项（x64 meson）。path_opts：gl 档不开 panthor-win，不用预编译产物与头替身；-Hmft 档三样都不读。
ARCH_PROFILES = {
    'd12': Profile('mesa/build.ps1', ('-D3d12',), main_dir='d3d12-{arch}', target='rk3588gpu_umd12 vulkan_panfrost'),
    'd3d': Profile('tools/pkg/x4-queued.ps1', ('-D3d10umd',), main_dir='x4-d3d10-{arch}'),
    'vk': Profile('mesa/build.ps1', (), ('arm64', 'x64'), main_dir='{arch}', target='vulkan_panfrost'),
    'gl': Profile('mesa/build.ps1', ('-Gl',), main_dir='gl-{arch}', path_opts=('rk3588gpu-driver-dir',)),
    'cl': Profile('mesa/build-opencl.ps1', (), main_dir='s14cl-{arch}', arch_args=(('x64', ('-Gallium', 'panfrost')),),
                  clean=CLEAN_DELETES),
    'hmft': Profile('mesa/build.ps1', ('-Hmft',), main_dir='hmft-{arch}', path_opts=()),
}
# mesa/ 之外、arch 一项的命令用到的构建脚本 -> 构建档（该档的全部架构）；'guest' 是 Linux 来宾档。mesa/ 下的构建脚本
# （mesa/build.ps1、x4-panfrost.ps1、build-opencl.ps1）经组件表选中，不在此列。
BUILD_SCRIPT_PROFILES = {
    'tools/pkg/x4-queued.ps1': ('d3d',),
    'tools/lib/build-queue.ps1': tuple(ARCH_PROFILES),
    'tools/wsl/build-panvk-linux.ps1': ('guest',),
    'tools/wsl/build-panvk-linux.sh': ('guest',),
}
# 组件（tools/build.ps1 的组件表）-> 构建档，照 build-total.sh 各组件由哪一步编出。
COMPONENT_PROFILES = {
    'umd-d3d': ('d3d',),
    'umd-d3d12': ('d12',),
    'umd-vk-gl': ('vk', 'gl'),
    'umd-cl': ('cl',),
    'hmft': ('hmft',),
}
# mesa/cross/ 下的机器文件只影响用它的档与架构：(文件名, 档, 架构, 是否来宾档)，按整个文件名查，同一文件可有几行（取
# 并集）。依据各构建脚本取哪份：-Hmft 档用 *-msvc，其余档用 *-clangcl；mesa/build-opencl.ps1 另叠 opencl-rust-*；
# mesa/build.ps1 与 build-opencl.ps1 的 x64 只用 win-x64-*.ini（本机档，没有构建机文件）；x4-panfrost.ps1（d3d 档）的
# x64、x86 按脚本内的模板在构建目录旁生成交叉文件，不读 i686-clangcl.txt 与 win-x64-clangcl.ini，三个架构都取
# build-x64-clangcl.txt 作构建机文件；tools/wsl/build-panvk-linux.ps1 取 linux-aarch64-gnu.txt。
CROSS_SCOPES = (
    ('linux-aarch64-gnu.txt', (), (), True),
    ('opencl-rust-arm64.txt', ('cl',), ('arm64',), False),
    ('opencl-rust-x64.ini', ('cl',), ('x64',), False),
    ('opencl-rust-x86.txt', ('cl',), ('x86',), False),
    ('aarch64-msvc.txt', ('hmft',), ('arm64',), False),
    ('i686-msvc.txt', ('hmft',), ('x86',), False),
    ('win-x64-msvc.ini', ('hmft',), ('x64',), False),
    ('build-x64-msvc.txt', ('hmft',), ('arm64', 'x86'), False),
    ('aarch64-clangcl.txt', ('d12', 'd3d', 'vk', 'gl', 'cl'), ('arm64',), False),
    ('i686-clangcl.txt', ('d12', 'gl', 'cl'), ('x86',), False),
    ('win-x64-clangcl.ini', ('d12', 'vk', 'gl', 'cl'), ('x64',), False),
    ('build-x64-clangcl.txt', ('d12', 'vk', 'gl', 'cl'), ('arm64', 'x86'), False),
    ('build-x64-clangcl.txt', ('d3d',), ARCHES, False),
)
# mesa/cross/ 下不用于任何构建档的机器文件与原因：改它们不选 mesa、arch 两类，写一条 NOTE。两张表都没有的文件同样
# 不选，NOTE 提示把它登记进 CROSS_SCOPES。
_DIAG_VARIANT = 'a diagnostic variant of aarch64-clangcl.txt for ARM64 unit test differences, not used to build the driver package'
CROSS_UNUSED = {
    'aarch64-clangcl-fpoff.txt': _DIAG_VARIANT,
    'aarch64-clangcl-zfill.txt': _DIAG_VARIANT,
    'linux-x86_64-gnu.txt': 'only for manual x86_64 guest test builds',
}
# 只改机器文件时不判 PASS。按 meson 1.12.1 的源码：ninja 触发的重新生成是 meson setup --reconfigure（mesonmain.py
# 的 --internal regenerate），不带 --clearcache；每次都重读机器文件（environment.py 的 Environment.__init__）。
# 增量构建里生效的只有：编译器、链接器与依赖查找以外的 [binaries]（如 bindgen、windres、ar），不参与依赖查找的
# [properties]。沿用第一次配置结果的有：编译器（interpreter.py 的 add_languages_for 先取 coredata.compilers）及其
# 链接器（c_ld、cpp_ld 只在探测编译器时读，compilers/detect.py、linkers/detect.py）；已找到的依赖（存在
# coredata.dat 的 coredata.deps，dependencyfallbacks.py 的 _get_cached_dep 先取），因此 pkg-config、cmake、[cmake]
# 与 pkg_config_libdir 的改动对它们不生效；[built-in options]（initialize_from_top_level_project_call 只在
# first_invocation 时调用）。本工具分不出改的是哪一项，这样的项记 SKIP 并写这条原因；终端另写 TODO_NOTES['cross']：
# 要确认后几类改动，须在新配置的目录上编译，由目录原主或维护者决定。
CROSS_ONLY = ('only machine files changed ({files}): an incremental build rereads them but keeps the compilers, linkers, '
              'found dependencies and [built-in options] of the first meson setup, so a PASS here would not show that '
              'this change builds')
CROSS_PART = ('machine file changes only partly covered by this incremental build: {files} (meson keeps the compilers, '
              'linkers, found dependencies and [built-in options] of the first setup)')
# cl 档的头替身不在本工作树时的原因（opencl_winshim）：重新配置也改不了，因此不给改法，要做的事写在 TODO_NOTES['cl']。
CL_ELSEWHERE = ('mesa/build-opencl.ps1 takes the header shims from {shim}, the mesa directory of the source tree (the '
                'rusticl bindgen include path needs both in one mesa directory), not from this worktree; reconfiguring '
                'the directory would not change that, so gw test does not build the cl profile here')
# 这两类 SKIP 的改动本脚本编不到：终端各写一条 NOTE（{names} 是这些项的构建目录名），写出要做的事，免得改动长期
# 无人编译。出包用的 pkg-merge-* 同样是增量构建（tools/pkg/build-total.sh），CROSS_ONLY 上方沿用第一次配置的几类
# 改动出包时同样编不进，因此两条都写出包前是否 -Clean 由维护者决定：cl 档先于机器文件判定，槽位里只改 opencl-rust-*
# 时只出 cl 这一条。出包带不带 opencl 部分见 tools/build.ps1 的档位表。
TODO_NOTES = {
    'cross': ('machine file change not built here: {names}. To do: an incremental build of these directories (gw test '
              '--json gives the commands) picks up only the [binaries] other than compilers, linkers, pkg-config and '
              'cmake (such as bindgen) and the [properties] outside dependency lookup; compilers, linkers (c_ld, '
              'cpp_ld), dependencies already found (pkg-config, cmake, [cmake], pkg_config_libdir) and [built-in '
              'options] keep the first meson setup, so to confirm such a change configure a fresh directory (a new '
              '-BuildDir, or -Clean, which wipes it: the owner of the directory or the orchestrator decides); before '
              'the next package build the orchestrator decides on -Clean for the package build directories that use '
              'the file'),
    'cl': ('cl profile not built in this slot: {names}. To do: after the merge, a package build that includes the opencl '
           'part (component umd-cl changed, or -PkgInclude opencl) builds it against the main worktree\'s mesa/winshim, '
           'which then has the change; the orchestrator decides when, and, if the change includes machine files '
           '(opencl-rust-*), whether to -Clean the package build directories first: that build is incremental and '
           'keeps their compilers, linkers and found dependencies'),
}
# Linux 来宾档：tools/wsl/build-panvk-linux.ps1 在 WSL 里交叉编 aarch64 的 PanVK（含 WDDM 的 kmod 后端）与 zink。
# 改动的组件编进 kmod（COMPONENT_SUITES 里有 kmod）时选中。构建目录在 WSL 的 Linux 文件系统上：槽位用
# /root/<槽位>-lnx-aarch64，主工作树用脚本缺省的 /root/vrt-lnx-aarch64。运行前探查（不在 --list 时启动 WSL）：没有
# wsl.exe、发行版或该目录的 build.ninja 时记 SKIP；存的源码目录、机器文件、预编译产物与契约头目录不属于本工作树时同样
# 记 SKIP（该脚本每次都 meson setup --reconfigure，在别人的目录上会改写）。该脚本每次都以 rk3588gpu-driver-dir 传
# 契约头目录，缺省是它所在工作树的 driver/，本项因此不另传 -DriverDir：由本工作树运行过该脚本的来宾目录，契约头目录
# 即属于本工作树。产物写进运行目录，不覆盖出包读的 <工作树>/out/linux-aarch64/。
GUEST_SCRIPT = 'tools/wsl/build-panvk-linux.ps1'
GUEST_CROSS = 'linux-aarch64-gnu.txt'
GUEST_OPTS = ('rk3588gpu-driver-dir', 'pan-precomp-dir')
GUEST_DISTRO = 'Ubuntu-24.04'
GUEST_COMPONENTS = tuple(c for c, s in COMPONENT_SUITES.items() if 'kmod' in s)
WSL_EXE = 'wsl.exe'

# 脚本给 cl 的 /I 读不出时的兜底包含目录（各主机自测都传 /I driver，uapi 组另传 test\compat）。
DEFAULT_INC = ('driver', 'test/compat')

SRC_RE = re.compile(r'(?<![A-Za-z0-9_$])([A-Za-z0-9_]+)\\[A-Za-z0-9_\\]+\.c\b')
# /I$root\<目录> 与 /I$(Join-Path $root '<目录>')
INC_DIRECT_RE = re.compile(r'''/I\$root\\([A-Za-z0-9_.\\-]+)|/I\$\(Join-Path\s+\$root\s+(['"])([^'"]+)\2\s*\)''', re.I)
# ($列表 | ForEach-Object { "/I$_" })：列表变量另行赋值，取其中的 Join-Path $root '<目录>'
INC_LIST_RE = re.compile(r'''\$([A-Za-z_]\w*)\s*\|\s*ForEach-Object\s*\{\s*"/I\$_"\s*\}''', re.I)
JOIN_ROOT_RE = re.compile(r'''Join-Path\s+\$root\s+(['"])([^'"]+)\1''', re.I)
DIAG_LINE_RE = re.compile(r'^(?P<path>.*?)\((?P<line>\d+)(?:,\d+)?\)\s*:\s*(?P<what>(?:warning|error) [A-Z]+\d+)')
INC_RE = re.compile(r'(?m)^[ \t]*#[ \t]*include[ \t]*"([^"]+)"')
PS1_RE = re.compile(r'(?<![A-Za-z0-9_.-])([A-Za-z0-9_][A-Za-z0-9_-]*\.ps1)\b', re.I)
ASAN_PARAM_RE = re.compile(r'\[switch\]\s*\$Asan\b', re.I)
NOASAN_PARAM_RE = re.compile(r'\[switch\]\s*\$NoAsan\b', re.I)
DIAG_RE = re.compile(r'\b(warning|error) [A-Z]+\d+')
# 槽位工作树 <主工作树名>-wt-<字母>（WORKFLOW.md 第 3 节）。gpu-win-wt-pkg-d、gpu-win-review 一类不是槽位。
SLOT_DIR_RE = re.compile(r'^(?P<main>.+)-wt-(?P<slot>[A-Za-z]+)$')
# 构建脚本拷进 <工作树>/mesa/out/ 的产物目录：<yyyyMMdd-HHmmss>-<档>\<架构>\，各档都写 source.txt（含 builddir 一行）。
MESA_OUT_RE = re.compile(r'^\d{8}-\d{6}-(?:d3d12|x4umd|hmft|opencl|d3d10umd)$')


class Usage(Exception):
    """参数错误：消息是一句英文原因，退出码 2。"""


@dataclass
class Item:
    name: str
    kind: str
    exe: str                     # pwsh：pwsh -NoProfile -File <argv>；python：python -I -X utf8 <argv>
    argv: list
    why: list = field(default_factory=list)
    hits: int = 0
    env: dict = field(default_factory=dict)
    paths_file: list = field(default_factory=list)     # 运行前写进 {run}/check-paths.txt 的路径
    note: str = ''
    missing: str = ''            # 不能运行的原因（缺脚本、缺构建目录等）；运行时记失败
    unavailable: str = ''        # 本机不具备的原因（arch 一项缺构建目录、源码树等）；运行时记 SKIP，不算失败
    probe: object = None         # 运行前的探查，返回不具备的原因或空串（归属、占用、来宾档的 WSL）；不在 --list 时调用
    analyze_logs: list = field(default_factory=list)   # --analyze 时按这些日志复判
    analyze_srcs: list = field(default_factory=list)   # --analyze 时编的源文件（已知告警表判断条目是否该出现）
    build_dir: object = None     # arch 一项的 Windows 构建目录：运行后把它拷进 mesa/out/ 的产物移进运行目录
    covers: set = field(default_factory=set)            # 选中它的全部文件（why 只留前 WHY_MAX 个）
    todo: tuple = ()             # (TODO_NOTES 的键, 构建目录名)：记 SKIP 而改动要另找时机编译的项，select 合写一条 NOTE
    table: object = None         # 选中它的选测表那一行（ToolTest、PyTest 或 HostTest）：结果缓存按它展开输入文件
    heavy: bool = False          # 经全机重任务名额运行（HEAVY_KINDS 与慢测名单里的长测，由 mark_heavy 标出）
    lock_dir: str = ''           # 运行期间独占的构建目录（共用 test/out 的一条线、mesa 与 arch 的构建目录）
    skip_why: str = ''           # --skip-item 点名不运行的项：记 SKIP 的原因

    def add_why(self, path: str) -> None:
        self.hits += 1
        self.covers.add(path)
        if len(self.why) < WHY_MAX and path not in self.why:
            self.why.append(path)

    def case_file(self, prefix: str = '') -> str:
        """Python 单测记逐用例用时的文件名（在运行目录里）；其他项为空串（按输出行到达时刻估）。
        只认 `-m unittest` 的项：`py` 一类里也有直接跑脚本的（单测里造的桩），它们没有用例可记。"""
        if self.kind == 'py' and list(self.argv[:2]) == ['-m', 'unittest']:
            return f'{prefix}{_slug(self.name)}-cases.json'
        return ''

    def command(self, run_dir: str = '{run}', case_file: str = '') -> list:
        args = [a.replace('{run}', run_dir) for a in self.argv]
        if self.exe == 'builtin':
            return ['builtin', self.name, *args]
        if self.exe == 'pwsh':
            return ['pwsh', '-NoProfile', '-File', *args]
        if case_file:
            # 经本文件的 --unittest-cases 运行：输出、末行与退出码同 python -m unittest，另写每用例用时。
            # 参数去掉 '-m unittest'：清单里的 argv 是给解释器的，本文件自己调 unittest.main。
            return ['python', '-I', '-X', 'utf8', str(Path(__file__).resolve()), '--unittest-cases',
                    f'{run_dir}/{case_file}' if run_dir else case_file, *args[2:]]
        return ['python', '-I', '-X', 'utf8', *args]


# ---- 改动的文件 ------------------------------------------------------------------------------------------------

def _lines(root: Path, *args: str) -> list:
    out = common.git(root, '-c', 'core.quotepath=false', *args)
    return [x.strip().replace('\\', '/') for x in out.splitlines() if x.strip()]


def changed_files(root: Path, base: str) -> tuple[str, list]:
    """返回 (合并基, 改动的文件)。base 不是提交时抛 Usage，其余 git 错误抛 common.GitError。"""
    try:
        full = common.git(root, 'rev-parse', '--verify', '--quiet', f'{base}^{{commit}}')
    except common.GitError:
        raise Usage(f'--base {base!r} is not a commit in {root}')
    mb = common.git(root, 'merge-base', full, 'HEAD')
    files = set(_lines(root, 'diff', '--name-only', '--no-renames', mb, 'HEAD'))
    files.update(_lines(root, 'diff', '--name-only', '--no-renames', 'HEAD'))
    files.update(_lines(root, 'ls-files', '--others', '--exclude-standard'))
    return mb, sorted(files)


def given_paths(paths: list, paths_file: str | None) -> list:
    """--paths 与 --paths-file 的并集。清单读不出时抛 Usage。"""
    items = [p for v in paths for p in str(v).split(',')]
    if paths_file:
        full = Path(paths_file).resolve()
        try:
            items += full.read_text(encoding='utf-8-sig').splitlines()
        except (OSError, UnicodeDecodeError) as e:
            raise Usage(f"cannot read paths file '{full}': {getattr(e, 'strerror', None) or e}")
    return sorted({x.strip().replace('\\', '/') for x in items if x.strip()})


# ---- 主机自测的依赖 --------------------------------------------------------------------------------------------

def _read(path: Path) -> str:
    return path.read_text(encoding='utf-8', errors='replace')


def _paren_body(text: str, start: int) -> str:
    """text[start] 之后到配对的右括号之前的文本（start 指向左括号之后）。不配对时取到末尾。"""
    depth, i = 1, start
    while i < len(text) and depth:
        depth += {'(': 1, ')': -1}.get(text[i], 0)
        i += 1
    return text[start:i - 1] if depth == 0 else text[start:]


def script_inc_dirs(root: Path, text: str) -> tuple:
    """脚本正文给 cl 的 /I 目录中位于仓库内、存在的那些，仓库相对、/ 分隔，按出现次序去重。认三种写法：
    "/I$root\\<目录>"、"/I$(Join-Path $root '<目录>')"，以及 ($列表 | ForEach-Object { "/I$_" }) 里列表变量
    $列表 = @(…) 中的 Join-Path $root '<目录>'（run-kshim.ps1 的写法）。其余写法（如 /I$gen 指向构建产物）不认。"""
    found = [m.group(1) or m.group(3) for m in INC_DIRECT_RE.finditer(text)]
    for m in INC_LIST_RE.finditer(text):
        a = re.search(r'\$' + re.escape(m.group(1)) + r'\s*=\s*@?\(', text, re.I)
        if a:
            found += [j.group(2) for j in JOIN_ROOT_RE.finditer(_paren_body(text, a.end()))]
    out: dict = {}
    top = os.path.normcase(str(root))
    for d in found:
        full = os.path.normpath(os.path.join(root, d.replace('\\', '/')))
        if not os.path.normcase(full).startswith(top + os.sep) or not os.path.isdir(full):
            continue
        rel = os.path.relpath(full, root).replace('\\', '/')
        out.setdefault(rel.lower(), rel)
    return tuple(out.values())


class Closure:
    """若干源文件加上它们逐层包含的头文件。结果是仓库相对、/ 分隔、小写的路径集合。
    #include "…" 依次在包含者所在目录、inc_dirs（脚本给 cl 的 /I 目录）、DEFAULT_INC 下找，取第一个存在的。"""

    def __init__(self, root: Path, inc_dirs=(), names: dict | None = None):
        self.root = root
        dirs: dict = {}
        for d in (*inc_dirs, *DEFAULT_INC):
            dirs.setdefault(d.lower(), root / d)
        self.inc_dirs = tuple(dirs.values())
        # 文件 -> 它 #include "…" 的名字：只与文件有关，几个闭包共用，每个文件只读一次
        self.names = {} if names is None else names
        self.cache: dict = {}
        self._tops: dict = {}

    def includes(self, full: Path) -> list:
        key = os.path.normcase(str(full))
        if key not in self.cache:
            if key not in self.names:
                self.names[key] = [m.group(1) for m in INC_RE.finditer(_read(full))] if full.is_file() else []
            found = []
            for name in self.names[key]:
                for d in (full.parent, *self.inc_dirs):
                    cand = Path(os.path.normpath(d / name))
                    if cand.is_file():
                        found.append(cand)
                        break
            self.cache[key] = found
        return self.cache[key]

    def _top(self, name: str) -> bool:
        k = name.lower()
        if k not in self._tops:
            self._tops[k] = (self.root / name).is_dir()
        return self._tops[k]

    def of(self, text: str) -> set:
        """脚本正文写出的 .c 的闭包：路径以仓库顶层目录开头的才算（$bin\\x.c 一类不算）。文件不在也记上：脚本仍引用
        已删除的文件时，删除这一改动要选中它。"""
        return self.files(Path(os.path.normpath(self.root / m.group(0).replace('\\', '/')))
                          for m in SRC_RE.finditer(text) if self._top(m.group(1)))

    def files(self, starts) -> set:
        """给定文件（绝对路径）的闭包。"""
        seen: dict = {}
        todo = list(starts)
        while todo:
            f = todo.pop()
            k = os.path.normcase(str(f))
            if k in seen:
                continue
            seen[k] = f
            todo.extend(self.includes(f))
        return {os.path.relpath(f, self.root).replace('\\', '/').lower() for f in seen.values()}


@dataclass
class HostTest:
    name: str
    argv: list
    deps: set
    extra: tuple
    asan: str           # default：缺省开 ASan（声明 -NoAsan）；switch：声明 -Asan 开关；none：都没有
    inc: tuple = ()     # 从正文读出的 /I 目录（script_inc_dirs）
    sources: tuple = () # ((目录, 通配), …)：脚本按目录取、正文不写文件名的源文件（DIRECTORY_SOURCES）


def _asan_mode(text: str) -> str:
    if NOASAN_PARAM_RE.search(text):
        return 'default'
    return 'switch' if ASAN_PARAM_RE.search(text) else 'none'


def _helpers(root: Path, text: str) -> set:
    """正文里提到的 test/ 下的辅助脚本（hostcl.ps1 等，不含别的 run*.ps1）。"""
    out = set()
    for m in PS1_RE.finditer(text):
        name = m.group(1)
        if not name.lower().startswith('run') and (root / 'test' / name).is_file():
            out.add(f'test/{name}'.lower())
    return out


def script_dirs(stem: str) -> tuple:
    """run-<名>.ps1 对应的 test/ 下的目录名：<名> 本身；<名> 含连字符时另加连字符换成下划线的写法。
    脚本名按惯例用连字符，C 源码目录常用下划线（run-rga3-oracle.ps1 的源码与抽取脚本在 test/rga3_oracle/）。"""
    name = stem[4:]
    return tuple(dict.fromkeys((name, name.replace('-', '_'))))


def host_tests(root: Path) -> list:
    test = root / 'test'
    names: dict = {}
    out = []
    run = test / 'run.ps1'
    if run.is_file():
        text = _read(run)
        at = [text.find(f"if (Test-Group '{g}')") for g in ('fw', 'uapi', 'core')]
        if at[0] < 0 or at[1] < at[0] or at[2] < at[1]:
            raise RuntimeError('test/run.ps1: group sections fw, uapi, core not found in this order')
        helpers = _helpers(root, text)
        asan = _asan_mode(text)
        # 两组各给 cl 不同的 /I（uapi 另有 test\compat），各按本组的正文读
        for g, (a, b), extra in (('fw', at[0:2], ('test/run.ps1', 'tools/fwparse.py', 'firmware/mali_csffw.bin')),
                                 ('uapi', at[1:3], ('test/run.ps1', 'test/compat/'))):
            inc = script_inc_dirs(root, text[a:b])
            out.append(HostTest(f'run.ps1 -Only {g}', ['test/run.ps1', '-Only', g],
                                Closure(root, inc, names).of(text[a:b]) | helpers, extra, asan, inc))
    for s in sorted(test.glob('run-*.ps1'), key=lambda p: p.name.lower()):
        if s.name.lower() == 'run-changed.ps1':
            continue
        text = _read(s)
        inc = script_inc_dirs(root, text)
        cl = Closure(root, inc, names)
        dirs = script_dirs(s.stem)
        extra = (f'test/{s.name}', *(f'test/{d}/' for d in dirs), *HOST_EXTRA.get(s.name.lower(), ()))
        # test/<名>/ 下的 .c 由脚本按目录取、正文不写文件名：与正文写出的 .c 一样逐层找包含
        subdir = cl.files(sorted(c for d in dirs for c in (test / d).glob('*.c')))
        out.append(HostTest(s.name, [f'test/{s.name}'], cl.of(text) | subdir | _helpers(root, text), extra,
                            _asan_mode(text), inc, DIRECTORY_SOURCES.get(s.name.lower(), ())))
    # idd\test\run.ps1：随包发布的虚拟显示器单测。归主机自测而不是工具自测：它编的是 idd\ 下编进包的纯函数头
    # （idd_render_policy.h、idd_vmon_policy.h、idd_edid.h、idd_swapchain_policy.h，idd\ 即 tools\build.ps1 的 vmon
    # 组件），出包自测要挡的正是这类源文件（tools\build.ps1 第 1 步 -Skip tool,check 只跑主机自测与编译检查）。
    # 它不在 test\ 下、名字也不是 run-<名>.ps1，按上面的目录约定推不出输入，因此在这里单列：idd\test\ 整目录（四个
    # .cpp、三份 test-vmon-*.ps1 与夹具）、这些 .cpp 逐层包含的 idd\*.h，以及三份 test-vmon-*.ps1 读的驱动源文件、
    # 板上脚本与两份切片（test-vmon-identity.ps1 读 rk3588idd.cpp 与 ccd-topo.ps1 的常量表；test-vmon-log.ps1 回放
    # 两份 board-checks.psd1 的切片，经 tools\ci\lib\ 的同一个判定）。
    idd = root / 'idd' / 'test' / 'run.ps1'
    if idd.is_file():
        cl = Closure(root, (), names)
        deps = cl.files(sorted((root / 'idd' / 'test').glob('*.cpp')))
        out.append(HostTest('idd/test/run.ps1', ['idd/test/run.ps1'], deps, (
            'idd/test/', 'idd/rk3588idd.cpp', 'idd/ccd-topo.ps1', 'idd/vmon-log.ps1', 'idd/vmon-config.ps1',
            'docs/virtual-display/driver/monitors/board-checks.psd1',
            'docs/virtual-display/config/policy/board-checks.psd1',
            'tools/ci/lib/'), _asan_mode(_read(idd))))
    return out


def glob_hit(path: str, globs) -> bool:
    """文件是否落在某个 (目录, 通配) 上（只看该目录下的一层，与 Get-ChildItem -Filter 相同）。"""
    pl = path.lower()
    for d, pat in globs:
        dl = d.lower().rstrip('/') + '/'
        rest = pl[len(dl):]
        if pl.startswith(dl) and rest and '/' not in rest and fnmatch.fnmatchcase(rest, pat.lower()):
            return True
    return False


def glob_files(index: set, globs) -> set:
    """(目录, 通配) 在 index 里的文件（小写、仓库相对）。"""
    return {f for f in index if glob_hit(f, globs)}


def prefix_hit(path: str, prefixes) -> bool:
    p = path.lower()
    for x in prefixes:
        x = x.lower()
        if (x.endswith('/') and p.startswith(x)) or p == x:
            return True
    return False


# ---- 选择 ------------------------------------------------------------------------------------------------------

def lintable(path: str) -> bool:
    """旧 run-changed.ps1 交给 doc-lint 的文件：.md 文档与代码目录下的文件；design/、tasks/（三份流程文档除外）、
    archive/、logs/ 不查。是否存在由调用方判断。"""
    if re.match(r'^tasks/(README|board|process)\.md$', path, re.I):
        return True
    if re.match(r'^(design|tasks|archive|logs)/', path, re.I):
        return False
    return bool(re.search(r'\.md$', path, re.I) or re.match(r'^(driver|test|tools|idd|umdfwd|mesa/tests)/', path, re.I))


def doc_lint_classify(root: Path) -> tuple:
    """check 一类（doc-lint）查哪些文件取 tools/doc-lint.py 的 classify：类别不是 None（不查的目录）也不是 'other'（不在任何检查
    范围）的文件，在 --base 下由它检查。先取被测工作树的那一份，没有时取本工具旁边的。
    返回 (classify 或 None, 载入失败的原因)。doc-lint.py 载入 gwlib 失败时以 SystemExit 结束，一并当作载入失败。"""
    for p in dict.fromkeys((root / DOC_LINT, TOOLS / 'doc-lint.py')):
        if not p.is_file():
            continue
        try:
            spec = importlib.util.spec_from_file_location('gw_doc_lint', p)
            mod = importlib.util.module_from_spec(spec)
            # 先登记进 sys.modules：doc-lint.py 里的 dataclass 要按模块名找到所在模块
            sys.modules['gw_doc_lint'] = mod
            spec.loader.exec_module(mod)
            return mod.classify, ''
        except (Exception, SystemExit) as e:  # noqa: BLE001  另一个工具载入出错：写明原因，按全部要查处理
            return None, f'{common.rel(p, root)} could not be loaded ({type(e).__name__}: {e})'
    return None, f'{DOC_LINT} not found'


def check_relevant(path: str, classify) -> bool:
    """check 一类（doc-lint.py）要查的文件。classify 为 None（检查器载入不了）时一律算要查：随后的 check 一项会报出原因。"""
    return classify is None or classify(path) not in (None, 'other')


def shared_items(root: Path, files: list, asan: bool) -> tuple[dict, list]:
    """build、host 与 tool 三类。host 与 tool 按文件逐个判断、首次选中的次序排列（与旧 run-changed.ps1 相同），
    build 排在它们之前。返回 (项名 -> Item, 说明)。"""
    plan: dict = {}
    builds: dict = {}
    notes = []
    hosts = host_tests(root)

    def add_host(h: HostTest, why: str) -> None:
        if h.name not in plan:
            it = Item(h.name, 'host', 'pwsh', list(h.argv), table=h)
            # 缺省开 ASan 的脚本不传 -NoAsan；只有要求打开才开的脚本在 --asan 时加 -Asan。
            if h.asan == 'default':
                it.note = 'ASan on by default (the script has -NoAsan)'
            elif asan and h.asan == 'switch':
                it.argv.append('-Asan')
            elif asan:
                it.note = 'the script has no -Asan switch; run without ASan'
            plan[h.name] = it
        plan[h.name].add_why(why)

    for f in files:
        fl = f.lower()
        if fl in ALL_HOST_TRIGGERS:
            for h in hosts:
                add_host(h, f)
        for h in hosts:
            if fl in h.deps or prefix_hit(f, h.extra) or glob_hit(f, h.sources):
                add_host(h, f)
        for kind, table, into in (('build', BUILD_CHECKS, builds), ('tool', TOOL_TESTS, plan)):
            for t in table:
                p_hit = prefix_hit(f, t.prefixes) and (not t.exts or fl.endswith(t.exts))
                l_hit = bool(t.leaf and fl.rsplit('/', 1)[-1] == t.leaf.lower())
                if p_hit or l_hit:
                    if t.name not in into:
                        into[t.name] = Item(t.name, kind, 'pwsh', [t.script, *t.args], table=t)
                    into[t.name].add_why(f)
    # 仅改 board-checks.psd1（未改运行器或库）时只校验改动的那几份文件（约 1 秒），不重跑整套 270 秒运行器回放。
    br = plan.get('test-board-run')
    if br is not None and br.table is not None:
        br_pfx = any(prefix_hit(f, br.table.prefixes) for f in br.covers)
        br_specs = sorted(f for f in br.covers if f.lower().rsplit('/', 1)[-1] == 'board-checks.psd1' and (root / f).is_file())
        if not br_pfx and br_specs:
            br.argv = [br.table.script, '-SpecsOnly', ','.join(br_specs)]
            br.note = f'specs-only fast validation for {len(br_specs)} changed board-checks.psd1'
    if asan and any(it.note.startswith('the script has no') for it in plan.values()):
        notes.append('--asan: host scripts without an -Asan switch ran without ASan (see the item notes)')
    return {**builds, **plan}, notes


def py_items(root: Path, files: list) -> dict:
    plan: dict = {}
    for f in files:
        names = [t.file for t in PY_TESTS if prefix_hit(f, t.prefixes) or f.lower() == f'tools/test/{t.file}'.lower()]
        m = re.match(r'^tools/test/(test_[A-Za-z0-9_]+\.py)$', f, re.I)
        if m and m.group(1) not in names:
            names.append(m.group(1))
        for name in names:
            if not (root / 'tools' / 'test' / name).is_file():
                continue
            if name not in plan:
                row = next((t for t in PY_TESTS if t.file == name), PyTest(name, (f'tools/test/{name}',)))
                plan[name] = Item(name, 'py', 'python', ['-m', 'unittest', 'discover', '-s', 'tools/test', '-p', name],
                                  table=row)
            plan[name].add_why(f)
    return plan


def compile_item(root: Path, files: list, analyze: bool) -> Item | None:
    srcs = [f for f in files if re.match(r'^driver/[^/]+\.c$', f, re.I) and (root / f).is_file()]
    script = [f for f in files if f.lower() == KERNEL_ONE]
    sample = bool(script and not srcs and (root / KERNEL_ONE_SAMPLE).is_file())
    if sample:
        srcs = [KERNEL_ONE_SAMPLE]
    if not srcs:
        return None
    name = f'compile-kernel-one{" /analyze" if analyze else ""}'
    it = Item(name, 'compile', 'pwsh', [KERNEL_ONE, *srcs, '-OutDir', '{run}/kernel-one'])
    for s in script + ([] if sample else srcs):
        it.add_why(s)
    notes = [f'{KERNEL_ONE} changed: compiles {KERNEL_ONE_SAMPLE} as a sample'] if sample else []
    if analyze:
        it.env['_CL_'] = ANALYZE_CL
        it.analyze_logs = [f'kernel-one/{Path(s).stem}.log' for s in srcs]
        it.analyze_srcs = list(srcs)
        notes.append(f'_CL_={ANALYZE_CL}; judged from the per-file cl logs, ignoring the D9025 line about /analyze-')
    it.note = '; '.join(notes)
    if not (root / KERNEL_ONE).is_file():
        it.missing = f'{KERNEL_ONE} not found'
    return it


def _find_msbuild() -> str:
    """定位 64 位 MSBuild.exe；支持环境变量 GPUWIN_MSBUILD 覆盖（供自测与自定义安装使用）。"""
    if MSBUILD_ENV in os.environ:
        raw = os.environ.get(MSBUILD_ENV, '').strip()
        if not raw:
            return ''
        return raw if Path(raw).is_file() else (shutil.which(raw) or '')
    if Path(MSBUILD_DEFAULT).is_file():
        return MSBUILD_DEFAULT
    return shutil.which('MSBuild.exe') or ''


def _find_wdk_nuget(root: Path) -> tuple[Path, bool]:
    """定位 WDK ARM64 NuGet 包目录（与 tools/build.ps1 同一口径）。"""
    raw = os.environ.get(NUGET_ENV, '').strip()
    pkgs = Path(raw).resolve() if raw else (root.parent / 'if_re' / 'packages').resolve()
    ok = pkgs.is_dir() and any(pkgs.glob('Microsoft.Windows.WDK.ARM64.*'))
    return pkgs, ok


def kernel_ltcg_item(root: Path, files: list) -> Item | None:
    """改动涉及 driver/ 或 common/ 下的非文档文件且工程存在时，选中增量 Release|ARM64 LTCG 正式构建（0 警告）。

    common/ 的头由 GPU 内核驱动包含，改了要重编驱动。"""
    hits = [f for f in files if re.match(r'^(driver|common)/', f, re.I) and not f.lower().endswith('.md')]
    if not hits or not (root / KERNEL_VCXPROJ).is_file():
        return None
    it = Item('kernel-ltcg', 'compile', 'python',
              [str(Path(__file__).resolve()), '--kernel-ltcg-msbuild', KERNEL_VCXPROJ, '--log', '{run}/kernel-ltcg.log'])
    it.lock_dir = str(root / 'driver' / 'build')
    for f in hits:
        it.add_why(f)
    it.note = 'incremental Release|ARM64 MSBuild with LTCG (0 warnings required)'
    ms = _find_msbuild()
    pkgs, has_wdk = _find_wdk_nuget(root)
    if not ms:
        it.unavailable = (f'MSBuild.exe not found (expected {MSBUILD_DEFAULT} or {MSBUILD_ENV}; '
                          f'install VS 2022 BuildTools or use --skip-item kernel-ltcg)')
    elif not has_wdk:
        it.unavailable = (f'WDK ARM64 NuGet package not found under {pkgs} (expected Microsoft.Windows.WDK.ARM64.*; '
                          f'set {NUGET_ENV} or use --skip-item kernel-ltcg)')
    return it


def judge_ltcg_log(root: Path, log_path: Path, exit_code: int) -> tuple[bool, str, list[str]]:
    """按 MSBuild 退出码与日志中的警告/错误行复判 LTCG 构建：必须 0 警告 0 错误。"""
    text = _read(log_path) if log_path.is_file() else ''
    seen: list[str] = []
    seen_set: set[str] = set()
    for line in text.splitlines():
        if DIAG_RE.search(line):
            d = short_diag(root, line)
            if d not in seen_set:
                seen_set.add(d)
                seen.append(d)
    if exit_code == 0 and not seen:
        return True, f'kernel-ltcg: PASS ({KERNEL_VCXPROJ} Release|ARM64 LTCG: 0 warning(s), 0 error(s))', []
    first = seen[0] if seen else f'msbuild exited {exit_code}'
    return (False,
            f'kernel-ltcg: FAIL ({KERNEL_VCXPROJ} Release|ARM64 LTCG: expected exit 0 and 0 warning/error line(s), '
            f'got exit {exit_code} and {len(seen)} diagnostic(s), first: {first}; '
            f'fix the compiler/LTCG warnings in driver/ and re-run gw test)',
            seen)


def run_kernel_ltcg(argv: list) -> int:
    """--kernel-ltcg-msbuild <vcxproj> --log <log>：在当前工作树做增量 Release|ARM64 LTCG 构建并要求 0 警告。"""
    common.setup_stdio()
    ap = argparse.ArgumentParser(prog='host-ci --kernel-ltcg-msbuild')
    ap.add_argument('vcxproj')
    ap.add_argument('--log', required=True)
    a = ap.parse_args(argv)
    root = Path.cwd()
    ms = _find_msbuild()
    if not ms:
        print(f'kernel-ltcg: FAIL ({a.vcxproj}: expected MSBuild.exe at {MSBUILD_DEFAULT} or {MSBUILD_ENV}, '
              f'got none; install VS 2022 BuildTools)')
        return 1
    vcxproj = (root / a.vcxproj).resolve()
    log_path = Path(a.log)
    if not log_path.is_absolute():
        log_path = (root / log_path).resolve()
    log_path.parent.mkdir(parents=True, exist_ok=True)
    nuget_args = []
    raw_nuget = os.environ.get(NUGET_ENV, '').strip()
    if raw_nuget:
        nuget_args = [f'/p:R5tPkg={str(Path(raw_nuget).resolve()).rstrip("/\\\\")}/']
    cmd = [
        ms, str(vcxproj), '/t:Build', '/m', '/p:Configuration=Release', '/p:Platform=ARM64',
        '/p:SignMode=Off', '/p:SpectreMitigation=false', '/p:Rk3588GpuVersion=0.0.0.0', '/p:RkgDdiLevel=30',
        *nuget_args, '/nologo', '/v:minimal', f'/flp:LogFile={log_path};Verbosity=normal;Encoding=UTF-8',
    ]
    env = dict(os.environ, VSLANG='1033')
    try:
        p = subprocess.run(cmd, cwd=root, capture_output=True, text=True, encoding='utf-8', errors='replace', env=env)
    except OSError as e:
        print(f'kernel-ltcg: FAIL ({a.vcxproj}: expected MSBuild.exe to run, got {e}; check {MSBUILD_ENV})')
        return 1
    if not log_path.is_file():
        common.write_text(log_path, (p.stdout or '') + (p.stderr or ''))
    ok, summary, diags = judge_ltcg_log(root, log_path, p.returncode)
    for d in diags[:ANALYZE_SHOWN]:
        print(f'  {d}')
    if len(diags) > ANALYZE_SHOWN:
        print(f'  ... {len(diags) - ANALYZE_SHOWN} more diagnostic(s) in {common.rel(log_path, root)}')
    print(summary)
    return 0 if ok else 1


def fmtcheck_item(root: Path, files: list) -> Item | None:
    """改动 driver/*.c 或 tools/fmtcheck.py 本身时，自动选中格式串与实参个数检查。"""
    if not (root / FMTCHECK).is_file():
        return None
    srcs = [f for f in files if re.match(r'^driver/[^/]+\.c$', f, re.I) and (root / f).is_file()]
    tool_hit = [f for f in files if f.lower() == FMTCHECK]
    if tool_hit and not srcs:
        drv = root / 'driver'
        srcs = sorted(f'driver/{p.name}' for p in drv.glob('*.c')) if drv.is_dir() else []
    if not srcs:
        return None
    it = Item('fmtcheck', 'check', 'python', [FMTCHECK, *srcs])
    for f in tool_hit + [f for f in files if f in srcs]:
        it.add_why(f)
    it.note = f'checks GpuLog/RtlStringCbPrintfA format arguments across {len(srcs)} driver .c file(s)'
    return it


def static_gate_items(root: Path, files: list) -> list:
    """三项静态闸门（tools/ci/static-gates.py）：改动 tools/ 下的 .py 选 ruff-f；改动 driver/*.c、*.h 选 unref 与 ccn。
    改动闸门脚本或它的名单时三项都选（ruff-f 查脚本本身，ccn 量全部 driver 文件）。都只需几秒，不缓存（item_files）。"""
    if not (root / STATIC_GATES).is_file():
        return []
    low = {f.lower(): f for f in files}
    tool = STATIC_GATES in low
    py = [f for f in files if re.match(r'^tools/.+\.py$', f, re.I) and (root / f).is_file()]
    drv = [f for f in files if re.match(r'^driver/[^/]+\.[ch]$', f, re.I)]
    out = []
    if py:
        it = Item('ruff-f', 'check', 'python', [STATIC_GATES, 'ruff', *py])
        for f in py:
            it.add_why(f)
        it.note = f'ruff check --select F (unused imports and variables, undefined names) on {len(py)} tools/ file(s)'
        if not shutil.which('ruff'):
            it.unavailable = 'ruff is not on PATH (python -m pip install ruff)'
        out.append(it)
    if drv or tool or UNREF_KNOWN in low:
        it = Item('unref', 'check', 'python', [STATIC_GATES, 'unref'])
        for f in drv + [low[k] for k in (STATIC_GATES, UNREF_KNOWN) if k in low]:
            it.add_why(f)
        it.note = f'driver/ functions without a product caller must be listed in {UNREF_KNOWN}'
        out.append(it)
    if drv or tool or CCN_BASELINE in low:
        srcs = [f for f in drv if (root / f).is_file()]
        it = Item('ccn', 'check', 'python', [STATIC_GATES, 'ccn', *(srcs if srcs and not (tool or CCN_BASELINE in low)
                                                                    else ['--all'])])
        for f in drv + [low[k] for k in (STATIC_GATES, CCN_BASELINE) if k in low]:
            it.add_why(f)
        it.note = f'cyclomatic complexity over 50 only for the functions in {CCN_BASELINE}, never higher (lizard)'
        if not shutil.which('lizard'):
            it.unavailable = 'lizard is not on PATH (python -m pip install lizard)'
        out.append(it)
    return out


def _comment_kind(path: str) -> str | None:
    leaf = path.replace('\\', '/').rsplit('/', 1)[-1].lower()
    if leaf in COMMENT_BY_LEAF:
        return COMMENT_BY_LEAF[leaf]
    _, ext = os.path.splitext(leaf)
    return COMMENT_BY_EXT.get(ext)


def _is_comment_only_line(kind: str, line: str) -> bool:
    s = line.strip()
    if not s:
        return True
    if kind == 'c':
        return s == '*' or s.startswith(('//', '/*', '*/', '* ', '*\t'))
    if kind == 'powershell':
        return s.startswith(('#', '<#', '#>'))
    if kind in ('python', 'shell', 'cmake', 'meson'):
        return s.startswith('#')
    if kind == 'inf':
        return s.startswith(';')
    if kind == 'batch':
        low = s.lower()
        return s.startswith('::') or low == 'rem' or low.startswith(('rem ', 'rem\t'))
    if kind == 'xml':
        return s.startswith(('<!--', '-->'))
    return False


def is_comment_only_diff(root: Path, mb: str, code_files: list) -> bool:
    """判断 code_files 相对 mb 的所有差异块是否只改动了注释与空行（至少含一行非空注释改动）。"""
    if not mb or not code_files:
        return False
    try:
        diff = common.git(root, '-c', 'core.quotepath=false', 'diff', '-U0', '--no-renames', mb, '--', *code_files)
    except common.GitError:
        return False
    if not diff:
        return False
    seen: set[str] = set()
    cur_kind: str | None = None
    in_hunk = False
    has_comment = False
    for line in diff.splitlines():
        if line.startswith('diff --git '):
            cur_kind = None
            in_hunk = False
            continue
        if not in_hunk:
            if line.startswith(('new file mode ', 'deleted file mode ', 'Binary files ', 'GIT binary patch')):
                return False
            if line.startswith('+++ '):
                raw = line[4:].strip()
                if raw == '/dev/null':
                    return False
                rel = raw[2:] if raw.startswith('b/') else raw
                seen.add(rel.lower())
                cur_kind = _comment_kind(rel)
                if cur_kind is None:
                    return False
            elif line.startswith('@@ '):
                in_hunk = True
            continue
        if line.startswith('@@ '):
            continue
        if line.startswith('\\ '):
            continue
        if line.startswith(('+', '-')):
            if cur_kind is None:
                return False
            body = line[1:]
            if not _is_comment_only_line(cur_kind, body):
                return False
            if body.strip():
                has_comment = True
    return has_comment and seen == {f.lower() for f in code_files}


_COMMENT_LEX = {
    'c': re.compile(
        r'(?P<str>"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\')'
        r'|(?P<cmt>//[^\n]*|/\*[\s\S]*?\*/)'
    ),
    'powershell': re.compile(
        r'(?P<str>@"\r?\n[\s\S]*?\r?\n"@|@\'\r?\n[\s\S]*?\r?\n\'@|"(?:`.|[^"\n])*"|\'(?:\'\'|[^\'\n])*\')'
        r'|(?P<cmt><#[\s\S]*?#>|#[^\n]*)'
    ),
    'python': re.compile(
        r'(?P<str>[rRuUbBfF]{0,2}(?:"""[\s\S]*?"""|\'\'\'[\s\S]*?\'\'\'|"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'))'
        r'|(?P<cmt>#[^\n]*)'
    ),
    'shell': re.compile(r'(?P<str>"(?:\\.|[^"\\])*"|\'[^\']*\')|(?P<cmt>#[^\n]*)'),
    'cmake': re.compile(r'(?P<str>"(?:\\.|[^"\\])*")|(?P<cmt>#[^\n]*)'),
    'meson': re.compile(r'(?P<str>\'\'\'[\s\S]*?\'\'\'|\'(?:\\.|[^\'\\\n])*\')|(?P<cmt>#[^\n]*)'),
    'inf': re.compile(r'(?P<cmt>;[^\n]*)'),
    'batch': re.compile(r'(?im)^[ \t]*(?P<cmt>(?:::|rem(?:[ \t]|$))[^\n]*)'),
    'xml': re.compile(r'(?P<cmt><!--[\s\S]*?-->)'),
}


def _strip_comments_and_norm(kind: str, text: str) -> list[str]:
    """按语言词法剥离注释并归一化代码行：字符串字面量内原样保留，外侧连续空白合并为一个空格，空行丢弃。"""
    text = text.replace('\r\n', '\n').replace('\r', '\n')
    rx = _COMMENT_LEX.get(kind)
    if rx is None:
        return [s for s in (line.rstrip() for line in text.split('\n')) if s]
    parts: list[tuple[bool, str]] = []
    pos = 0
    for m in rx.finditer(text):
        if m.start() > pos:
            parts.append((False, text[pos:m.start()]))
        if m.lastgroup == 'str':
            parts.append((True, m.group(0)))
        else:
            parts.append((False, '\n' * m.group(0).count('\n') or ' '))
        pos = m.end()
    if pos < len(text):
        parts.append((False, text[pos:]))
    # 逐行重建：字符串外的连续水平空白折成单空格，行尾去空白，不含字符串字面量内容的纯空行跳过。
    out: list[str] = []
    buf: list[str] = []
    has_str = False
    for is_str, chunk in parts:
        segs = chunk.split('\n')
        for idx, seg in enumerate(segs):
            if idx > 0:
                line = ''.join(buf).rstrip(' \t')
                if line or has_str:
                    out.append(line)
                buf, has_str = [], False
            if is_str:
                buf.append(seg)
                if seg or len(segs) > 1:
                    has_str = True
            elif seg:
                buf.append(re.sub(r'[ \t]+', ' ', seg))
    line = ''.join(buf).rstrip(' \t')
    if line or has_str:
        out.append(line)
    return out


def run_comment_diff(root: Path, mb: str, paths: list[str]) -> tuple[bool, list[str]]:
    """纯 Python 复核 paths 相对 mb 去注释归一化后是否完全一致；返回 (是否全部一致, 日志行)。"""
    same_n = diff_n = 0
    lines: list[str] = []
    for rel in paths:
        p = subprocess.run(['git', '-C', str(root), 'show', f'{mb}:{rel}'], capture_output=True)
        old_b = p.stdout if p.returncode == 0 else b''
        full = root / rel
        new_b = full.read_bytes() if full.is_file() else b''
        kind = _comment_kind(rel)
        if kind is None:
            same = old_b == new_b
            tag = 'same (byte compare)' if same else 'DIFF (byte compare)'
        else:
            old_l = _strip_comments_and_norm(kind, old_b.decode('utf-8', errors='replace'))
            new_l = _strip_comments_and_norm(kind, new_b.decode('utf-8', errors='replace'))
            if old_l == new_l:
                same, tag = True, 'same'
            else:
                same = False
                i = next((k for k in range(min(len(old_l), len(new_l))) if old_l[k] != new_l[k]),
                         min(len(old_l), len(new_l)))
                tag = f'DIFF old:{i + 1} new:{i + 1}'
        same_n += same
        diff_n += not same
        lines.append(f'comment-diff: {rel}: {tag}')
    lines.append(f'comment-diff: {len(paths)} file(s): {same_n} same, {diff_n} DIFF')
    return diff_n == 0, lines


def comment_diff_item(root: Path, files: list, mb: str, scope: str) -> Item | None:
    """改动文件的所有代码差异块都只含注释行时，内置纯 Python 复核去注释后完全一致。"""
    if scope != 'base' or not mb or not files:
        return None
    non_md = [f for f in files if not f.lower().endswith('.md')]
    if not non_md:
        return None
    if any(not (root / f).is_file() or _comment_kind(f) is None for f in non_md):
        return None
    if not is_comment_only_diff(root, mb, non_md):
        return None
    it = Item('comment-diff', 'check', 'builtin', [mb, *non_md])
    for f in non_md:
        it.add_why(f)
    it.note = f'all changed hunks in {len(non_md)} file(s) touch only comment lines; verifying in-process'
    return it


def tmp_copy_notes(root: Path, depth_limit: int = 2) -> list[str]:
    """扫描 tmp/ 下有限深度内是否存在仓库（.git）、ref/ 或 mesa/tests/out/ 副本，命中时返回 NOTE 行。"""
    tmp = root / 'tmp'
    if not tmp.is_dir():
        return []
    found: list[str] = []

    def scan(cur, depth: int) -> None:
        # Windows 的目录项已有类型。末层往往有数万份日志，只对三个候选名做路径运算。
        try:
            with os.scandir(cur) as stream:
                entries = sorted((e for e in stream if e.name == '.git' or
                                  ((depth < depth_limit or e.name.lower() in ('ref', 'mesa'))
                                   and e.is_dir(follow_symlinks=False))),
                                 key=lambda e: e.name.lower())
        except OSError:
            return
        for entry in entries:
            name = entry.name
            low = name.lower()
            if depth == 0 and (low in TMP_SKIP_DIRS or low.startswith('test_')):
                continue
            if name == '.git':
                found.append(f'{Path(entry).relative_to(root).as_posix()} (.git)')
            elif low == 'ref':
                found.append(f'{Path(entry).relative_to(root).as_posix()}/ (ref/)')
            elif low == 'mesa' and (Path(entry) / 'tests/out').is_dir():
                found.append(f'{Path(entry).relative_to(root).as_posix()}/tests/out/ (mesa/tests/out/)')
            elif depth < depth_limit:
                scan(entry.path, depth + 1)

    scan(tmp, 0)
    if not found:
        return []
    more = f' (+{len(found) - UNOWNED_SHOWN} more)' if len(found) > UNOWNED_SHOWN else ''
    shown = ', '.join(found[:UNOWNED_SHOWN]) + more
    return [f'copy under tmp/: {shown} (expected no .git, ref/ or mesa/tests/out/ copy under tmp/; '
            f'got {len(found)} copy(ies); fix: remove the copy and use git show <commit>:<path> or read ref/ in place)']


def abi_listed(root: Path) -> set:
    p = root / ABI_LIST
    if not p.is_file():
        return set()
    return {s.strip().lower() for s in _read(p).splitlines() if s.strip() and not s.lstrip().startswith('#')}


def mesa_slot(root: Path) -> tuple[Path, Path, str, str]:
    """(缺省的 mesa 源码树, 构建目录的上级, 槽位字母, 不能推出构建目录的原因)。槽位 <主工作树名>-wt-<字母> 用主工作树
    的 mesa/src/mesa-<字母> 与 mesa/build/；主工作树本身用 mesa/src/mesa-26.0.8 与各脚本缺省的目录，槽位字母为空串。
    其余工作树（gpu-win-review、gpu-win-wt-pkg-d 一类）没有自己的构建目录：原因一栏写明，调用方据此记 SKIP 或要求
    给出目录，不借用主工作树的目录。"""
    main = common.main_worktree(root)
    base = main or root
    default = (base / 'mesa' / 'src' / 'mesa-26.0.8', base / 'mesa' / 'build', '')
    if main is None or os.path.normcase(str(main)) == os.path.normcase(str(root)):
        return (*default, '')
    m = SLOT_DIR_RE.match(root.name)
    if m and m.group('main').lower() == main.name.lower():
        x = m.group('slot')
        # 主仓与 Mesa 的槽位字母可以不同，先按实际检出的分支配对。
        if (root / '.git').is_file():
            branch = common.git(root, 'branch', '--show-current')
            if branch:
                owned = []
                for path in (main / 'mesa/src').glob('mesa-*'):
                    dot = path / '.git'
                    if not dot.is_file():
                        continue
                    ref = dot.read_text(encoding='utf8').strip().removeprefix('gitdir: ')
                    if (path / ref / 'HEAD').read_text(encoding='utf8').strip() == f'ref: refs/heads/{branch}':
                        owned.append(path)
                if len(owned) > 1:
                    return (*default, f'multiple Mesa worktrees have {branch} checked out')
                if owned:
                    return owned[0], main / 'mesa/build', owned[0].name.removeprefix('mesa-'), ''
                if branch.startswith('iss-'):
                    return (main / 'mesa/src' / ('mesa-' + x), main / 'mesa/build', x,
                            f'no paired Mesa tree for {branch}; do not use an unrelated checkout')
        return main / 'mesa' / 'src' / f'mesa-{x}', main / 'mesa' / 'build', x, ''
    return (*default, f'worktree {root.name} is neither the main worktree {main.name} nor a slot {main.name}-wt-<letter>, '
                      f'so it has no build directories of its own')


def build_dir_name(slot: str, profile: str, arch: str) -> str:
    """构建档在某架构上的构建目录名：槽位 <x>-<档>-<架构>，主工作树取该档脚本的缺省（Profile.main_dir）。"""
    return f'{slot}-{profile}-{arch}' if slot else ARCH_PROFILES[profile].main_dir.format(arch=arch)


def mesa_dirs(root: Path) -> tuple[Path, Path, str]:
    """缺省的 mesa 源码树、x64 构建目录与不能推出的原因：d12 档的 x64 目录，即槽位的 mesa/build/<x>-d12-x64，主工作树的
    mesa/build/d3d12-x64（mesa/build.ps1 -D3d12 的缺省）。"""
    src, parent, slot, why = mesa_slot(root)
    return src, parent / build_dir_name(slot, 'd12', 'x64'), why


def tests_dirs(root: Path) -> tuple[Path, Path, str]:
    """-Tests 档的 mesa 源码树、x64 构建目录与不能推出的原因：槽位的 mesa/build/<x>-tests-x64，主工作树的
    mesa/build/tests-x64。"""
    src, parent, slot, why = mesa_slot(root)
    return src, parent / (f'{slot}-tests-x64' if slot else TESTS_PROFILE.main_dir.format(arch='x64')), why


def cross_scope(path: str):
    """mesa/cross/ 下的机器文件 -> (用它的 (档, 架构) 集合, 是否来宾档, 不用于任何档的原因)；不是 mesa/cross/ 下的
    文件时为 None。CROSS_SCOPES 与 CROSS_UNUSED 都没有的文件同样不选，原因写明要登记。"""
    m = re.match(r'^mesa/cross/([^/]+)$', path, re.I)
    if not m:
        return None
    name = m.group(1).lower()
    rows = [r for r in CROSS_SCOPES if r[0] == name]
    if not rows:
        why = CROSS_UNUSED.get(name, 'not listed in CROSS_SCOPES of tools/ci/host-ci.py; add it there if a build uses it')
        return frozenset(), False, why
    pairs = frozenset((p, a) for _, profiles, arches, _ in rows for p in profiles for a in arches)
    return pairs, any(r[3] for r in rows), ''


def mesa_files(root: Path, files: list) -> list:
    """mesa 与 arch 两类看的文件：mesa/ 下的（mesa/tests/out/ 除外）、abi-headers.txt 与它列出的 driver/ 文件。"""
    listed = abi_listed(root)
    return [f for f in files if (f.lower().startswith('mesa/') and not f.lower().startswith('mesa/tests/out/'))
            or f.lower() == ABI_LIST or f.lower() in listed]


def component_map(root: Path, picked: list, args) -> tuple[dict | None, str]:
    """picked 的组件对应（build-batch.py 的 map_paths：dirty_components 与 by_path）。返回 (对应或 None, 出错原因)。"""
    try:
        bb = load_build_batch(root)
        tables = bb.load_tables(Path(args.tables) if args.tables else None)
        return bb.map_paths(picked, tables), ''
    except Exception as e:  # noqa: BLE001  另一个工具载入或调用出错：本项不能运行，写明原因
        return None, f'{BUILD_BATCH} could not map the files to components ({type(e).__name__}: {e})'


def _comps(cmap: dict, files: list) -> list:
    """files 命中的组件，按组件表的次序（dirty_components 的次序）。"""
    hit = {c for f in files for c in cmap['by_path'].get(f, [])}
    return [c for c in cmap['dirty_components'] if c in hit]


def load_build_batch(root: Path):
    spec = importlib.util.spec_from_file_location('gw_build_batch', root / BUILD_BATCH)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def _x64_d12(path: str) -> bool:
    """x64 meson 一项要不要看这个文件：mesa/cross/ 的机器文件只在用于 d12 档的 x64 构建时算。"""
    sc = cross_scope(path)
    return sc is None or ('d12', 'x64') in sc[0]


def _is_cross(path: str) -> bool:
    return cross_scope(path) is not None


# ---- 构建目录的归属 --------------------------------------------------------------------------------------------

def _same(a: str, b: str, pm=os.path) -> bool:
    """两个路径相同：规范化后比较，Windows 路径（os.path）不分大小写，WSL 里的路径（posixpath）区分。"""
    return pm.normcase(pm.normpath(a)) == pm.normcase(pm.normpath(b))


def foreign_options(opts: dict, source: str, root: str, names, pm=os.path) -> list:
    """names 中存的值不是本工作树期望位置（PATH_OPTIONS）的选项，每处写 '<选项>=<存的值>'。存空串（或目录早于该选项、
    没有存）时按 mesa 的缺省从源码目录推出再比，并写出推出的路径。"""
    out = []
    for name in names:
        want_rel, default_rel = PATH_OPTIONS[name]
        val = str(opts.get(name) or '')
        eff = val or (pm.normpath(pm.join(source, *default_rel)) if default_rel else '')
        if eff and _same(eff, pm.join(root, *want_rel), pm):
            continue
        shown = val or '<empty>'
        out.append(f'{name}={shown}' + (f' (mesa then uses {eff})' if eff and not val else ''))
    return out


def stored_config(d: Path) -> tuple[dict, list, str]:
    """构建目录存的配置，只读：(选项 -> 值, [(cross_file|native_file, 路径)…], 源码目录)。选项取
    meson-info/intro-buildoptions.json，源码目录取 meson-info/meson-info.json，登记的机器文件取
    meson-private/cmd_line.txt 的 [properties]（值是 Python 的字符串列表写法）。读不出时抛 OSError 或 ValueError。"""
    opts = {o['name']: o['value'] for o in json.loads((d / 'meson-info' / 'intro-buildoptions.json').read_text(encoding='utf-8'))}
    source = json.loads((d / 'meson-info' / 'meson-info.json').read_text(encoding='utf-8'))['directories']['source']
    return opts, machine_files((d / 'meson-private' / 'cmd_line.txt').read_text(encoding='utf-8')), source


def machine_files(cmd_line: str) -> list:
    out = []
    for line in cmd_line.splitlines():
        m = re.match(r'^(cross_file|native_file)\s*=\s*(.+)$', line.strip())
        if m:
            try:
                out += [(m.group(1), str(p)) for p in ast.literal_eval(m.group(2))]
            except (ValueError, SyntaxError) as e:
                raise ValueError(f'cmd_line.txt: cannot parse {line.strip()!r}') from e
    return out


def owned_machine_file(path: str, root: Path, d: Path) -> bool:
    """登记的机器文件属于本工作树：在本工作树的 mesa/cross/ 下；或在构建目录里（mesa/build.ps1 开 sccache 时的副本）；
    或是构建目录旁由构建脚本按模板生成的 <构建目录>.<后缀>（x4-panfrost.ps1 的 x64、x86 交叉文件）。"""
    full = os.path.normcase(os.path.normpath(path))
    cross = os.path.normcase(str(root / 'mesa' / 'cross')) + os.sep
    bd = os.path.normcase(os.path.normpath(str(d)))
    return full.startswith(cross) or full.startswith(bd + os.sep) or full.startswith(bd + '.')


def foreign_config(root: Path, src: Path, d: Path, prof: Profile) -> str:
    """构建目录 d 存的配置里不属于本工作树的各处，'; ' 相隔；全部属于时为空串。只读文件，不启动 meson。
    核对源码目录（须是 src）、prof.path_opts 列出的路径类选项与登记的机器文件。"""
    try:
        opts, machines, source = stored_config(d)
    except (OSError, ValueError, KeyError, TypeError) as e:
        return f'cannot read the stored configuration ({type(e).__name__}: {e})'
    bad = [] if _same(source, str(src)) else [f'source={source}']
    bad += foreign_options(opts, source, str(root), prof.path_opts)
    bad += [f'{kind}={p}' for kind, p in machines if not owned_machine_file(p, root, d)]
    return '; '.join(bad)


def opencl_winshim(root: Path, src: Path) -> Path:
    """mesa/build-opencl.ps1 给源码树 src 取的头替身目录，照该脚本的写法：src 放在 <某 mesa 目录>/src/<名字> 下、且那个
    mesa 目录有 winshim/include 与 pregen 时取它的 winshim（rusticl 的 bindgen 包含路径要求两者同属一个 mesa 目录），
    否则取运行脚本的工作树的 mesa/winshim。槽位的源码树在主工作树的 mesa/src/ 下，因此总是取主工作树的那一份。"""
    tree = src.parent.parent
    if src.parent.name.lower() == 'src' and (tree / 'winshim' / 'include').exists() and (tree / 'pregen').exists():
        return tree / 'winshim'
    return root / 'mesa' / 'winshim'


def fix_command(root: Path, src: Path, d: Path, prof: Profile, arch: str) -> str:
    """按本工作树重新配置该目录的命令（-Clean 重新登记机器文件）及其后果，由目录原主或维护者决定是否运行。"""
    cmd = [prof.script, *prof.args, '-Arch', arch, *dict(prof.arch_args).get(arch, ()), '-Src', str(src), '-BuildDir', str(d)]
    if 'rk3588gpu-driver-dir' in prof.path_opts:
        cmd += ['-DriverDir', str(root / 'driver')]
    return f'{" ".join([*cmd, "-Clean"])} ({prof.clean})'


def foreign_reason(root: Path, bad: str, fix: str, skip: str = 'arch') -> str:
    return (f'configured outside this worktree ({root.name}): {bad}. Building it here would rewrite or bypass that '
            f'configuration, so it is neither reconfigured nor built. Fix, for the owner of the directory or the '
            f'orchestrator to decide: reconfigure it for this worktree with {fix}; or use --skip {skip}')


# 查进程表：每个进程一行，进程号、父进程号、创建时刻（FILETIME 计数，取不到时为 0）、进程名、命令行，制表符相隔。
PROCESS_PS = ('[Console]::OutputEncoding = [Text.Encoding]::UTF8; $t = [char]9; '
              'Get-CimInstance Win32_Process | ForEach-Object { [string]$_.ProcessId + $t + $_.ParentProcessId + $t + '
              '$(if ($_.CreationDate) { $_.CreationDate.ToFileTimeUtc() } else { 0 }) + $t + $_.Name + $t + $_.CommandLine }')


def parse_processes(text: str) -> list:
    """PROCESS_PS 的输出 -> [(进程号, 父进程号, 创建时刻, 进程名, 命令行)…]；格式不符的行跳过。"""
    rows = []
    for line in text.splitlines():
        parts = line.split('\t', 4)
        if len(parts) == 5 and all(p.strip().isdigit() for p in parts[:3]):
            rows.append((int(parts[0]), int(parts[1]), int(parts[2]), parts[3].strip(), parts[4]))
    return rows


def lineage(rows: list, pid: int) -> set:
    """pid 与它沿父进程号上溯的各级祖先。Windows 会复用进程号：父进程退出后，它的号可能给了之后创建的别的进程，
    因此"父进程"的创建时刻晚于子进程时停止上溯；号指回已走过的进程（如 0 号）时同样停止。"""
    table = {r[0]: (r[1], r[2]) for r in rows}
    out = {pid}
    while pid in table:
        parent, born = table[pid]
        if parent in out or parent not in table or table[parent][1] > born:
            break
        out.add(parent)
        pid = parent
    return out


def busy_among(rows: list, needles: list, me: int) -> str:
    """rows（parse_processes）里命令行写着 needles 之一（构建目录）的进程，写 '<pid> <进程名>'；没有时为空串。
    本进程及其祖先除外：经 pwsh -Command、cmd /c 或 venv 的启动器运行 host-ci.py --mesa-build <目录> 时，这些上级进程
    的命令行同样写着该目录，它们是调用者自己，不是在用这个目录的别人。"""
    pats = [re.compile(re.escape(n.replace('\\', '/').rstrip('/').lower()) + r'''(?=$|[/"' ;,])''') for n in needles]
    mine = lineage(rows, me)
    found = [f'{pid} {name}' for pid, _, _, name, cmd in rows
             if pid not in mine and any(x.search(cmd.replace('\\', '/').lower()) for x in pats)]
    return ', '.join(found[:5]) + (f' (+{len(found) - 5})' if len(found) > 5 else '')


def busy_with(needles: list, timeout: int = 60) -> str:
    """命令行里写着 needles 之一（构建目录）的其他进程（busy_among）。构建脚本、meson 与 ninja 都把构建目录写在命令行上
    （ninja -C <目录>）；ninja 启动的编译器只写相对路径，ninja 还在时同样查得到。查不了进程表（没有 pwsh、超时）时
    返回空串：这一条只是尽力而为，限制写在模块文档。"""
    pwsh = shutil.which('pwsh')
    if not pwsh or not needles:
        return ''
    try:
        p = subprocess.run([pwsh, '-NoProfile', '-NonInteractive', '-Command', PROCESS_PS], capture_output=True,
                           timeout=timeout)
    except (OSError, subprocess.TimeoutExpired):
        return ''
    return busy_among(parse_processes(p.stdout.decode('utf-8', errors='replace')), needles, os.getpid())


BUSY_HEAD = 'another process is using '


def busy_reason(d, procs: str) -> str:
    return f'{BUSY_HEAD}{d} ({procs}); not started: rerun when it has finished'


def dir_probe(root: Path, src: Path, d: Path, prof: Profile, fix: str, skip: str):
    """运行前的探查：再核一次归属（选择之后目录可能被别人重新配置），再查是否有别的进程正在用这个目录。"""
    def probe() -> str:
        bad = foreign_config(root, src, d, prof)
        if bad:
            return foreign_reason(root, bad, fix, skip)
        procs = busy_with([str(d)])
        return busy_reason(d, procs) if procs else ''
    return probe


def mesa_item(root: Path, files: list, args, cmap: dict | None = None, why_bad: str = '') -> tuple[Item | None, list]:
    picked = [f for f in mesa_files(root, files) if _x64_d12(f)]
    if not picked:
        return None, []
    notes = []
    it = Item('meson x64', 'mesa', 'pwsh', [])
    for f in picked:
        it.add_why(f)
    if cmap is None and not why_bad:
        cmap, why_bad = component_map(root, picked, args)
    if cmap is None:
        it.missing = why_bad
        return it, notes
    comps = _comps(cmap, picked)
    suites: list = []
    for c in comps:
        for s in COMPONENT_SUITES.get(c, ()):
            if s not in suites:
                suites.append(s)
    idle = [c for c in comps if c not in COMPONENT_SUITES]
    if idle:
        notes.append(f'mesa: component(s) {", ".join(idle)} have no x64 meson suite; the package build covers them')
    # TESTS_SUITES 里的套件（d3d10umd 前端单测、gallium panfrost 单测）在 -D3d12 的目录里没有登记，交给 mesa_tests_item 那一个目录；这里只留这个目录能编的。
    suites = [s for s in suites if s not in TESTS_SUITES]
    if not suites:
        return None, notes
    src, build, not_slot = mesa_dirs(root)
    src = Path(args.mesa_src).resolve() if args.mesa_src else src
    build = Path(args.mesa_build).resolve() if args.mesa_build else build
    it.name = f'meson x64 --suite {",".join(suites)}'
    it.argv = ['mesa/build.ps1', '-D3d12', '-Arch', 'x64', '-Src', str(src), '-BuildDir', str(build),
               '-Test', '-Suites', ','.join(suites)]
    it.lock_dir = str(build)
    it.note = f'components {", ".join(comps)}'
    lack = [f'{what} {p}' for what, p in (('mesa source tree', src), ('x64 build directory', build)) if not p.is_dir()]
    prof = ARCH_PROFILES['d12']
    if not_slot and not (args.mesa_src and args.mesa_build):
        it.missing = f'{not_slot}; give --mesa-src and --mesa-build, or --skip mesa'
    elif lack:
        it.missing = (f'{" and ".join(lack)} not found; give --mesa-src and --mesa-build, or --skip mesa')
    elif not (root / 'mesa' / 'build.ps1').is_file():
        it.missing = 'mesa/build.ps1 not found'
    elif not (build / 'build.ninja').is_file():
        # 没配置过的目录由 mesa/build.ps1 新配置，按本工作树的契约头：没有别人的配置可改写
        it.argv[it.argv.index('-Test'):it.argv.index('-Test')] = ['-DriverDir', str(root / 'driver')]
    else:
        fix = fix_command(root, src, build, prof, 'x64')
        bad = foreign_config(root, src, build, prof)
        if bad:
            it.unavailable = foreign_reason(root, bad, fix, 'mesa')
            notes.append(f'mesa: {build.name} is configured outside this worktree; not built (reason in the report)')
        elif all(_is_cross(f) for f in picked):
            it.unavailable = CROSS_ONLY.format(files=', '.join(picked))
            it.todo = ('cross', build.name)
        else:
            it.probe = dir_probe(root, src, build, prof, fix, 'mesa')
            crossed = [f for f in picked if _is_cross(f)]
            if crossed:
                it.note += '; ' + CROSS_PART.format(files=', '.join(crossed))
    if args.asan:
        notes.append('--asan: mesa/build.ps1 has no ASan option; the meson tests ran without ASan')
    return it, notes


def mesa_tests_item(root: Path, files: list, args, cmap: dict | None = None, why_bad: str = '') -> tuple[Item | None, list]:
    """只能在 mesa/build.ps1 -Tests 那一档里编的套件（TESTS_SUITES）的一项：与 mesa 一项同一批文件、同一套选测规则，
    只换构建目录与档名。suite 取改动组件在 COMPONENT_SUITES 里属于 TESTS_SUITES 的那几项；没有时不出这一项。
    这个目录没配置过时由 build.ps1 新配置，按本工作树的契约头（-DriverDir），探测与停用的规则同 mesa 一项。"""
    picked = [f for f in mesa_files(root, files) if _x64_d12(f)]
    if not picked:
        return None, []
    if cmap is None and not why_bad:
        cmap, why_bad = component_map(root, picked, args)
    if cmap is None:
        return None, []          # mesa 一项已经按同一份对应写出原因
    comps = _comps(cmap, picked)
    suites: list = []
    for c in comps:
        for s in COMPONENT_SUITES.get(c, ()):
            if s in TESTS_SUITES and s not in suites:
                suites.append(s)
    if not suites:
        return None, []
    it = Item('meson x64 tests', 'mesa', 'pwsh', [])
    for f in picked:
        it.add_why(f)
    src, build, not_slot = tests_dirs(root)
    if args.mesa_src:
        src = Path(args.mesa_src).resolve()
    it.name = f'meson x64 tests --suite {",".join(suites)}'
    it.argv = ['mesa/build.ps1', '-Tests', '-Arch', 'x64', '-Src', str(src), '-BuildDir', str(build),
               '-Suites', ','.join(suites)]
    it.lock_dir = str(build)
    it.note = f'components {", ".join(comps)}'
    lack = [f'{what} {p}' for what, p in (('mesa source tree', src), ('x64 tests build directory', build)) if not p.is_dir()]
    prof = TESTS_PROFILE
    if not_slot and not args.mesa_src:
        it.missing = f'{not_slot}; give --mesa-src, or --skip mesa'
    elif lack:
        it.missing = f'{" and ".join(lack)} not found; create it with mesa/build.ps1 -Tests -Arch x64, or --skip mesa'
    elif not (root / 'mesa' / 'build.ps1').is_file():
        it.missing = 'mesa/build.ps1 not found'
    elif not (build / 'build.ninja').is_file():
        it.missing = (f'{build} is not configured; configure it once with mesa/build.ps1 -Tests -Arch x64 '
                      f'-BuildDir {build} (about one build), then rerun')
    else:
        fix = fix_command(root, src, build, prof, 'x64')
        bad = foreign_config(root, src, build, prof)
        if bad:
            it.unavailable = foreign_reason(root, bad, fix, 'mesa')
        else:
            it.probe = dir_probe(root, src, build, prof, fix, 'mesa')
    return it, []


# 来宾档的探查在 WSL 里运行的 sh：没有 build.ninja 时只打印 @@NOT；否则先逐个打印本工作树几处路径的 WSL 写法（wslpath），
# 再打印构建目录存的源码目录、选项与命令行记录，由 guest_foreign 比较。只读，不启动 meson。
GUEST_SH = ('d="$1"; shift; test -f "$d/build.ninja" || { echo @@NOT; exit 0; }; '
            'for p in "$@"; do wslpath -a -u "$p" 2>/dev/null || echo; done; '
            'echo @@INFO; cat "$d/meson-info/meson-info.json"; echo; echo @@OPTS; cat "$d/meson-info/intro-buildoptions.json"; '
            'echo; echo @@CMD; cat "$d/meson-private/cmd_line.txt"')


def guest_foreign(text: str) -> str:
    """GUEST_SH 的输出 -> 存的配置里不属于本工作树的各处（'; ' 相隔），全部属于时为空串。WSL 里的路径区分大小写。"""
    head, _, rest = text.partition('@@INFO')
    info, _, rest = rest.partition('@@OPTS')
    opts_text, _, cmd = rest.partition('@@CMD')
    want = [s.strip() for s in head.strip('\n').splitlines()]
    if len(want) != 4 or not all(want):
        return f'cannot map this worktree into WSL with wslpath (got {want!r})'
    src, cross, _, driver = want
    try:
        source = json.loads(info)['directories']['source']
        opts = {o['name']: o['value'] for o in json.loads(opts_text)}
        machines = machine_files(cmd)
    except (ValueError, KeyError, TypeError) as e:
        return f'cannot read the stored configuration ({type(e).__name__}: {e})'
    bad = [] if _same(source, src, posixpath) else [f'source={source}']
    root = posixpath.dirname(driver)
    bad += foreign_options(opts, source, root, GUEST_OPTS, posixpath)
    bad += [f'{kind}={p}' for kind, p in machines if p != cross]
    return '; '.join(bad)


def guest_unavailable(build_dir: str, wsl: str = WSL_EXE, distro: str = GUEST_DISTRO, root: Path | None = None,
                      src: Path | None = None) -> str:
    """来宾档的探查：缺 wsl.exe、发行版或构建目录的 build.ninja 时返回原因；给了 root、src 时另核构建目录存的配置是否
    属于本工作树（guest_foreign），并查是否有别的进程在用它。具备时返回空串。
    先用 wsl -l -q 查发行版（不启动 WSL 虚拟机），在列时才进发行版查目录（会启动虚拟机，约数秒）。"""
    exe = shutil.which(wsl)
    if not exe:
        return f'{wsl} not found on PATH'
    env = dict(os.environ, WSL_UTF8='1')
    paths = [] if root is None else [str(src), str(root / 'mesa' / 'cross' / GUEST_CROSS), str(root / 'mesa' / 'pregen'),
                                     str(root / 'driver')]
    try:
        p = subprocess.run([exe, '-l', '-q'], capture_output=True, env=env, timeout=60)
        listed = {s.strip().strip('\0') for s in p.stdout.decode('utf-8', errors='replace').replace('\0', '').splitlines()}
        if distro not in listed:
            return f'WSL distribution {distro} not installed'
        p = subprocess.run([exe, '-d', distro, '--exec', 'sh', '-c', GUEST_SH, 'sh', build_dir, *paths],
                           capture_output=True, env=env, timeout=180)
    except (OSError, subprocess.TimeoutExpired) as e:
        return f'cannot query WSL: {type(e).__name__}: {e}'
    out = p.stdout.decode('utf-8', errors='replace')
    if '@@NOT' in out:
        return (f'guest build directory {build_dir} in {distro} is not configured (no build.ninja), '
                f'configure it once with {GUEST_SCRIPT} -BuildDir {build_dir}')
    if root is None:
        return ''
    if p.returncode != 0:
        return f'cannot read the stored configuration of {build_dir} in {distro} (exit {p.returncode})'
    bad = guest_foreign(out)
    if bad:
        return foreign_reason(root, bad, f'{GUEST_SCRIPT} -MesaSrc {src} -BuildDir {build_dir} run from this worktree '
                                         f'(it passes this worktree\'s driver directory as rk3588gpu-driver-dir; when '
                                         f'the stored cross file is not this worktree\'s, it runs meson setup --wipe, '
                                         f'which empties the directory, and the build recompiles all of it)', 'arch')
    procs = busy_with([build_dir])
    return busy_reason(build_dir, procs) if procs else ''


def arch_items(root: Path, files: list, picked: list, cmap: dict | None, why_bad: str, args) -> tuple[list, list]:
    """多架构增量编译：每个 (构建档, 架构) 一项，按 ARCH_PROFILES 与 ARCHES 的次序；另有来宾档一项。picked 经组件表、
    files 里的 BUILD_SCRIPT_PROFILES 直接选档。返回 (项, 说明)。"""
    if picked and cmap is None:
        it = Item('arch', 'arch', 'pwsh', [])
        for f in picked:
            it.add_why(f)
        it.missing = why_bad
        return [it], []
    builds: dict = {}
    guest: list = []
    for f in picked:
        comps = cmap['by_path'].get(f, [])
        sc = cross_scope(f)
        for p in dict.fromkeys(p for c in comps for p in COMPONENT_PROFILES.get(c, ())):
            for a in ARCH_PROFILES[p].arches:
                if sc is None or (p, a) in sc[0]:
                    builds.setdefault((p, a), []).append(f)
        if (sc[1] if sc else True) and any(c in GUEST_COMPONENTS for c in comps):
            guest.append(f)
    for f in files:
        for p in BUILD_SCRIPT_PROFILES.get(f.lower(), ()):
            if p == 'guest':
                guest.append(f)
                continue
            for a in ARCH_PROFILES[p].arches:
                builds.setdefault((p, a), []).append(f)
    if not builds and not guest:
        return [], []
    default_src, parent, slot, not_slot = mesa_slot(root)
    src = Path(args.mesa_src).resolve() if args.mesa_src else default_src
    shim = opencl_winshim(root, src)
    items, foreign = [], []
    for p, prof in ARCH_PROFILES.items():
        for a in ARCHES:
            if (p, a) not in builds:
                continue
            d = parent / build_dir_name(slot, p, a)
            # 不传 -DriverDir：下面核对过存的值就是本工作树的 driver/；传了在别人的目录上会引起改写
            argv = [prof.script, *prof.args, '-Arch', a, *dict(prof.arch_args).get(a, ()), '-Src', str(src),
                    '-BuildDir', str(d)]
            if prof.target:
                argv += ['-Target', prof.target]
            it = Item(f'arch {d.name}', 'arch', 'pwsh', argv)
            it.build_dir = d
            it.lock_dir = str(d)
            why = builds[(p, a)]
            for f in why:
                it.add_why(f)
            fix = fix_command(root, src, d, prof, a)
            crossed = [f for f in why if _is_cross(f)]
            if not (root / prof.script).is_file():
                it.missing = f'{prof.script} not found'
            elif not_slot:
                it.unavailable = not_slot
            elif not src.is_dir():
                it.unavailable = f'mesa source tree {src} not found'
            elif p == 'cl' and not _same(str(shim), str(root / 'mesa' / 'winshim')):
                # 不论目录在不在、归谁：照该脚本的写法重新配置也还是别处的头替身
                it.unavailable = CL_ELSEWHERE.format(shim=shim)
                it.todo = ('cl', d.name)
            elif not d.is_dir():
                it.unavailable = f'no build directory {d}'
            elif not (d / 'build.ninja').is_file():
                it.unavailable = f'build directory {d} is not configured (no build.ninja)'
            elif bad := foreign_config(root, src, d, prof):
                it.unavailable = foreign_reason(root, bad, fix)
                foreign.append(d.name)
            elif len(crossed) == len(why):
                it.unavailable = CROSS_ONLY.format(files=', '.join(crossed))
                it.todo = ('cross', d.name)
            else:
                it.probe = dir_probe(root, src, d, prof, fix, 'arch')
                if crossed:
                    it.note = CROSS_PART.format(files=', '.join(crossed))
            items.append(it)
    if guest:
        gdir = f'/root/{slot}-lnx-aarch64' if slot else '/root/vrt-lnx-aarch64'
        it = Item(f'arch {gdir.rsplit("/", 1)[-1]} (WSL guest)', 'arch', 'pwsh',
                  [GUEST_SCRIPT, '-MesaSrc', str(src), '-BuildDir', gdir, '-OutDir', '{run}/linux-aarch64',
                   '-Distro', GUEST_DISTRO])
        for f in guest:
            it.add_why(f)
        if not (root / GUEST_SCRIPT).is_file():
            it.missing = f'{GUEST_SCRIPT} not found'
        elif not_slot:
            it.unavailable = not_slot
        elif not src.is_dir():
            it.unavailable = f'mesa source tree {src} not found'
        elif all(_is_cross(f) for f in guest):
            it.unavailable = CROSS_ONLY.format(files=', '.join(guest))
            it.todo = ('cross', gdir.rsplit('/', 1)[-1])
        else:
            it.probe = lambda d=gdir: guest_unavailable(d, root=root, src=src)
            it.note = f'WSL {GUEST_DISTRO} {gdir}; its stored configuration is checked before running'
        items.append(it)
    notes = []
    if not_slot:
        notes.append(f'arch: {not_slot}; no build is run')
    if foreign:
        notes.append(f'arch: {len(foreign)} build director{"y is" if len(foreign) == 1 else "ies are"} configured '
                     f'outside this worktree and not built: {", ".join(foreign)} (options and fix per item in the log)')
    return items, notes


def check_item(root: Path, files: list, base: str, scope: str) -> tuple[Item | None, list]:
    classify, why = doc_lint_classify(root)
    notes = [f'{why}; gw check is selected for every changed file'] if classify is None and files else []
    rel = [f for f in files if check_relevant(f, classify)]
    if not rel:
        return None, notes
    if scope == 'base':
        it = Item(f'gw check --base {base}', 'check', 'python', ['tools/gw.py', 'check', '--base', base])
    else:
        it = Item('gw check --paths-file', 'check', 'python', ['tools/gw.py', 'check', '--paths-file', '{run}/check-paths.txt'])
        it.paths_file = [f for f in rel if (root / f).is_file()]
    for f in rel:
        it.add_why(f)
    if os.environ.get('GPUWIN_STRICT_LINT', '').strip() != '1':
        it.env['GPUWIN_LEAN_LINT'] = '1'
    return it, notes


def todo_notes(items: list) -> list:
    """只改机器文件、cl 档在槽位里而记 SKIP 的项（Item.todo）：每类合写一条 NOTE，写出要做的事。给了 --skip 也写：
    改动同样没有编译。mesa 一项与 arch 的 d12 档 x64 是同一个构建目录，名字只写一次。"""
    out = []
    for key, text in TODO_NOTES.items():
        names = dict.fromkeys(it.todo[1] for it in items if it.todo and it.todo[0] == key)
        if names:
            out.append(text.format(names=', '.join(names)))
    return out


def select(root: Path, files: list, args, base: str, scope: str, mb: str = '') -> tuple[list, list]:
    """本脚本的全部项，按 check、compile、py、build、host 与 tool（旧次序）、mesa、arch 排列。返回 (项, 说明)。"""
    items, notes = [], []
    ck, more = check_item(root, files, base, scope)
    notes += more
    if ck:
        items.append(ck)
    cp = compile_item(root, files, args.analyze)
    if cp:
        items.append(cp)
    ltcg = kernel_ltcg_item(root, files)
    if ltcg:
        items.append(ltcg)
    fc = fmtcheck_item(root, files)
    if fc:
        items.append(fc)
    items += static_gate_items(root, files)
    cd = comment_diff_item(root, files, mb, scope)
    if cd:
        items.append(cd)
    items += list(py_items(root, files).values())
    shared, more = shared_items(root, files, args.asan)
    items += list(shared.values())
    notes += more
    mfiles = mesa_files(root, files)
    cmap, why_bad = component_map(root, mfiles, args) if mfiles else (None, '')
    mi, more = mesa_item(root, files, args, cmap, why_bad)
    notes += more
    if mi:
        items.append(mi)
    # 只能在 -Tests 档里编的套件（d3d10umd 前端与 gallium panfrost 的单测）另成一项：它们不在 -D3d12 的目录里。
    ti, more = mesa_tests_item(root, files, args, cmap, why_bad)
    notes += more
    if ti:
        items.append(ti)
    ai, more = arch_items(root, files, mfiles, cmap, why_bad, args)
    items += ai
    notes += more
    notes += todo_notes(items)
    hdr = [f for f in files if re.match(r'^driver/[^/]+\.h$', f, re.I)]
    if hdr and cp is None and ltcg is None:
        notes.append(f'{len(hdr)} driver header(s) changed and no driver .c: only the host tests that include them '
                     f'check them here; the package build compiles the kernel')
    unused = {}
    for f in files:
        sc = cross_scope(f)
        if sc and sc[2]:
            unused[f] = sc[2]
            notes.append(f'{f}: {sc[2]}; no build is selected for it')
    if files and not items:
        notes.append(f'no item covers the {len(files)} changed file(s): {_shown(files)}')
    elif files:
        # check 一类只查格式与注释；除它之外没有一项覆盖的代码与数据文件列出来，漏选看得见。.md 文档只归 check 一类。
        tested = set().union(*(it.covers for it in items if it.kind != 'check'))
        lone = [f for f in files if f not in tested and f not in unused and not f.lower().endswith('.md')]
        if lone:
            notes.append(f'no test covers {len(lone)} changed file(s) (gw check at most): {_shown(lone)}')
    mark_heavy(root, items)
    return items, notes


def slow_tests(root: Path) -> set:
    """慢测名单（SLOW_TABLE，被测工作树里的那一份）里的文件：小写的仓库相对路径。名单不在时为空集；格式不对时抛
    RuntimeError，写明行号。表的读法只在判法 SLOW_GUARD 一处。"""
    table = root / SLOW_TABLE
    if not table.is_file():
        return set()
    mod = sys.modules.get('gw_slow_guard')
    if mod is None:
        spec = importlib.util.spec_from_file_location('gw_slow_guard', SLOW_GUARD)
        mod = importlib.util.module_from_spec(spec)
        # 先登记再执行：dataclass 装饰 Row 时要按模块名取 sys.modules 里的模块
        sys.modules[spec.name] = mod
        spec.loader.exec_module(mod)
    try:
        return set(mod.load(table))
    except (OSError, ValueError) as e:
        raise RuntimeError(f'{SLOW_TABLE}: {e}') from e


def item_test_file(it: Item) -> str:
    """这一项运行的测试文件（小写的仓库相对路径）：Python 单测是 tools/test/<文件>，工具自测是它的脚本；其余为空串。"""
    if isinstance(it.table, PyTest):
        return f'tools/test/{it.table.file}'.lower()
    if isinstance(it.table, ToolTest):
        return it.table.script.lower()
    return ''


def host_lane(it: Item) -> bool:
    """共用 test/out（主机自测的编译产物与 vcvars 缓存）的项：host、compile 两类与 SERIAL_HOST_NAMES。"""
    return it.kind in SERIAL_HOST or (it.kind == 'tool' and it.name in SERIAL_HOST_NAMES)


def mark_heavy(root: Path, items: list) -> None:
    """标出经全机重任务名额运行的项（heavy）与运行期间独占 test/out 的项（lock_dir）：
    - heavy：HEAVY_KINDS 各类与慢测名单里的长测（test-crit-run 的各节都算）；
    - test/out：共用它的一条线（host_lane）。本工具先取目录锁、再取名额，项里的 test/run*.ps1 见到环境变量就不再取。
      次序与别处一致（先目录、后名额）：项里的脚本若在持有名额之后才取目录锁，就可能与另一个 host-ci.py 互相等成死锁。
    mesa 与 arch 的构建目录在选出时设。"""
    slow = slow_tests(root)
    out = str(root / 'test' / 'out')
    for it in items:
        specs_only = it.name == 'test-board-run' and '-SpecsOnly' in it.argv
        it.heavy = (not specs_only) and (it.kind in HEAVY_KINDS or item_test_file(it) in slow)
        if host_lane(it) and not it.lock_dir:
            it.lock_dir = out


def skip_items(items: list, names: list) -> None:
    """--skip-item：按项名（不分大小写）点名不运行的项，它们记 SKIP。名字不是选中的项时抛 Usage，列出选中的项。
    用途：整份慢测改用 -k 选测另跑时，其余各项照常经本脚本运行。"""
    by = {it.name.lower(): it for it in items}
    bad = [n for n in names if n.lower() not in by]
    if bad:
        raise Usage(f'--skip-item: no selected item named {", ".join(bad)} (selected: {_names(items, 12)})')
    for n in names:
        by[n.lower()].skip_why = 'skipped by --skip-item'


def _shown(files: list) -> str:
    more = f' (+{len(files) - UNOWNED_SHOWN} more)' if len(files) > UNOWNED_SHOWN else ''
    return ', '.join(files[:UNOWNED_SHOWN]) + more


# ---- 运行 ------------------------------------------------------------------------------------------------------

def last_line(path: Path) -> str:
    try:
        text = path.read_bytes().decode('utf-8', errors='replace')
    except OSError:
        return ''
    for s in reversed(text.splitlines()):
        if s.strip():
            return s.strip()[:300]
    return ''


# ---- 逐用例用时 -----------------------------------------------------------------------------------------------

def top_cases(cases: list, shown: int = CASES_TOP) -> list:
    """最慢的前 shown 条：按秒数降序，同秒按名字，便于两次运行逐行比较。"""
    return sorted(cases, key=lambda c: (-c['seconds'], c['name']))[:shown]


def line_cases(arrivals: list, t0: float) -> list:
    """按输出行的到达时刻估算逐用例用时（PowerShell 与其他项）：一行的用时 = 它到达的时刻减去上一行到达的时刻，
    第一行减去启动时刻，即这一行报告的那一步花了多久。空行不记，但把计时点往前挪。arrivals 是 [(时刻, 字节行)]。"""
    out, last = [], t0
    for at, raw in arrivals:
        text = raw.decode('utf-8', errors='replace').strip()
        if text:
            out.append({'name': text[:CASE_NAME_MAX], 'seconds': round(at - last, 2), 'status': ''})
        last = at
    return out


def read_cases(path: Path) -> list:
    """--unittest-cases 写的那份 JSON 的用例表；读不出时为空（该项照样按退出码判）。"""
    try:
        return json.loads(path.read_text(encoding='utf-8')).get('cases') or []
    except (OSError, ValueError):
        return []


def slow_lines(results: list) -> list:
    """单独运行（alone）而超过 SLOW_SECONDS 秒的项：一项一行，按秒数降序。格式
    SLOW <项> <秒> s (top case <用例> <秒> s)；没有逐用例用时（项没跑出输出、或 --skip 一类）时写 (no case timing)。"""
    slow = sorted((r for r in results if r.get('alone') and r['seconds'] > SLOW_SECONDS),
                  key=lambda r: (-r['seconds'], r['name']))
    out = []
    for r in slow:
        top = r['cases'][0] if r.get('cases') else None
        tail = f'(top case {top["name"]} {top["seconds"]:.1f} s)' if top else '(no case timing)'
        out.append(f'SLOW {r["name"]} {r["seconds"]:.0f} s {tail}')
    return out


def _parse_discover_argv(argv: list) -> tuple[str, str, list[str]] | None:
    """解析标准的 ['discover', '-s', <dir>, '-p', <file>, ...] 参数（支持多个 -k）；不匹配时返回 None 回退 unittest。"""
    if not argv or argv[0] != 'discover':
        return None
    s_dir = ''
    pat = ''
    k_list: list[str] = []
    i = 1
    while i < len(argv):
        a = argv[i]
        if a in ('-v', '--verbose'):
            i += 1
        elif a == '-s' and i + 1 < len(argv):
            s_dir = argv[i + 1]
            i += 2
        elif a == '-p' and i + 1 < len(argv):
            pat = argv[i + 1]
            i += 2
        elif a == '-k' and i + 1 < len(argv):
            k_list.append(argv[i + 1])
            i += 2
        else:
            return None
    if not s_dir or not pat or any(ch in pat for ch in '*?['):
        return None
    return s_dir, pat, k_list


# 默认启用 pytest-xdist 并行的中型/重型 Python 测试（与 slow-tests.txt 合并；小桩文件不启 xdist，省去拉起 worker 开销）。
_EXTRA_XDIST_PY = frozenset((
    'tools/test/test_doc_lint.py',
    'tools/test/test_hooks.py',
    'tools/test/test_gen_dashboard.py',
    'tools/test/test_gw_new.py',
    'tools/test/test_heavy.py',
    # 用例按 pytest 写，unittest discover 收不到，须经 pytest 运行
    'tools/test/test_linkr_pix.py',
))


def _is_xdist_py(root: Path, rel_key: str) -> bool:
    return rel_key in _EXTRA_XDIST_PY or rel_key in slow_tests(root)


def _try_pytest_cases(path: str, argv: list) -> int | None:
    """对中重型 Python 单测（或显式启用 GPUWIN_PYTEST=force / GPUWIN_TESTMON=1）改经 pytest-xdist / testmon 运行，
    写出与 --unittest-cases 相同结构的 JSON 用例用时与末尾摘要行；不可用或 GPUWIN_PYTEST=0 时返回 None 回退 unittest。"""
    mode = os.environ.get('GPUWIN_PYTEST', '1').strip().lower()
    use_testmon = os.environ.get('GPUWIN_TESTMON', '').strip() == '1'
    # 显式 GPUWIN_PYTEST=0 时无条件退回 unittest（含单测内层调用，避免外层 fast 模式的 GPUWIN_TESTMON=1 泄漏）。
    if mode in ('0', 'false', 'off', 'no'):
        return None
    parsed = _parse_discover_argv(argv)
    if not parsed:
        return None
    s_dir, pat, k_list = parsed
    target = Path(s_dir) / pat
    if not target.is_file():
        return None
    rel_key = target.as_posix().lower()
    is_multi = _is_xdist_py(Path.cwd(), rel_key)
    if not (is_multi or use_testmon or mode in ('force', 'all')):
        return None
    try:
        import importlib.util as _iu
        if _iu.find_spec('pytest') is None:
            return None
        has_xdist = _iu.find_spec('xdist') is not None
        has_testmon = _iu.find_spec('testmon') is not None
        tm_dir = Path.cwd() / 'tmp' / 'ci-host' / 'testmon'
        tm_file = tm_dir / f'{target.stem}.testmondata'
        cold_ok = os.environ.get('GPUWIN_TESTMON_COLD', '').strip() == '1'
        # 冷启动（尚无 .testmondata）且支持 xdist 的多用例重测改走并行 xdist，避免缺省 fast 模式退化为单线程慢跑。
        run_testmon = use_testmon and has_testmon and (tm_file.is_file() or cold_ok or not (has_xdist and is_multi))
        if use_testmon and not run_testmon and not (has_xdist and is_multi):
            return None
        if not run_testmon and not has_xdist and mode not in ('force', 'all'):
            return None
        import pytest  # type: ignore
    except Exception:
        return None

    t0 = time.monotonic()
    cases_map: dict[str, dict] = {}
    counts = {'fail': 0, 'error': 0, 'skip': 0, 'xfail': 0, 'xpass': 0}

    def _node_to_id(nodeid: str) -> str:
        parts = nodeid.split('::')
        stem = Path(parts[0]).stem
        return '.'.join([stem, *parts[1:]]) if len(parts) > 1 else stem

    class _Collector:
        def pytest_runtest_logreport(self, report):
            nid = _node_to_id(report.nodeid)
            rec = cases_map.setdefault(nid, {'name': nid, 'seconds': 0.0, 'status': 'PASS'})
            rec['seconds'] = round(rec['seconds'] + float(getattr(report, 'duration', 0.0)), 2)
            if report.when == 'setup':
                if report.skipped:
                    rec['status'] = 'XFAIL' if getattr(report, 'wasxfail', None) else 'SKIP'
                elif report.failed:
                    rec['status'] = 'ERROR'
            elif report.when == 'call':
                if report.failed:
                    rec['status'] = 'FAIL'
                elif report.skipped:
                    rec['status'] = 'XFAIL' if getattr(report, 'wasxfail', None) else 'SKIP'
                elif getattr(report, 'wasxfail', None):
                    rec['status'] = 'XPASS'
            elif report.when == 'teardown' and report.failed and rec['status'] == 'PASS':
                rec['status'] = 'ERROR'

    pargs = ['-q', '--no-header', '-p', 'no:cacheprovider', str(target)]
    if k_list:
        pargs += ['-k', ' or '.join(k_list)]
    prev_tm = os.environ.get('TESTMON_DATAFILE')
    saved_leak = {k: os.environ.pop(k, None) for k in ('GPUWIN_TESTMON', 'GPUWIN_TESTMON_COLD', 'GPUWIN_PYTEST_ACTIVE')}
    try:
        if run_testmon:
            tm_dir.mkdir(parents=True, exist_ok=True)
            os.environ['TESTMON_DATAFILE'] = str(tm_file)
            pargs += ['--testmon']
        elif has_xdist:
            w = os.environ.get('GPUWIN_PYTEST_WORKERS', '').strip()
            if not w:
                try:
                    active = int((saved_leak.get('GPUWIN_PYTEST_ACTIVE') or '1').strip() or '1')
                except ValueError:
                    active = 1
                w = str(cpu.recommended_pytest_workers(active))
            pargs += ['-n', w, '--dist=worksteal']
        rc = int(pytest.main(pargs, plugins=[_Collector()]))
        if run_testmon and rc in (0, 5) and not cases_map:
            # 指纹变化可能来自 testmon 跟踪不到的编译器、夹具或非 Python 输入，按原文件和 -k 实跑。
            pargs.remove('--testmon')
            if has_xdist and is_multi:
                pargs.extend(['-n', str(cpu.recommended_pytest_workers(1)), '--dist=worksteal'])
            rc = int(pytest.main(pargs, plugins=[_Collector()]))
    finally:
        for k, v in saved_leak.items():
            if v is not None:
                os.environ[k] = v
        if run_testmon:
            if prev_tm is None:
                os.environ.pop('TESTMON_DATAFILE', None)
            else:
                os.environ['TESTMON_DATAFILE'] = prev_tm

    cases = list(cases_map.values())
    for c in cases:
        st = c['status']
        if st == 'FAIL':
            counts['fail'] += 1
        elif st == 'ERROR':
            counts['error'] += 1
        elif st == 'SKIP':
            counts['skip'] += 1
        elif st == 'XFAIL':
            counts['xfail'] += 1
        elif st == 'XPASS':
            counts['xpass'] += 1
    common.write_text(Path(path), json.dumps({'schema': 1, 'cases': cases}, ensure_ascii=False) + '\n')
    dt = time.monotonic() - t0
    n = len(cases)
    noun = 'test' if n == 1 else 'tests'
    print(f'\nRan {n} {noun} in {dt:.3f}s\n', flush=True)
    # 退出成功只表示选择器运行正常。外层按 cases 区分跳过与真正通过，不缓存空结果。
    if rc in (0, 5) and counts['fail'] == 0 and counts['error'] == 0:
        if not n:
            print('SKIP (testmon: 0 affected)' if run_testmon else 'SKIP (no matching cases)', flush=True)
            return 0
        notes = []
        if counts['skip']:
            notes.append(f'skipped={counts["skip"]}')
        if counts['xfail']:
            notes.append(f'expected failures={counts["xfail"]}')
        print(f'OK ({", ".join(notes)})' if notes else 'OK', flush=True)
        return 0
    bad = []
    if counts['fail']:
        bad.append(f'failures={counts["fail"]}')
    if counts['error']:
        bad.append(f'errors={counts["error"]}')
    if counts['xpass']:
        bad.append(f'unexpected successes={counts["xpass"]}')
    print(f'FAILED ({", ".join(bad) or f"exit={rc}"})', flush=True)
    return 1


def unittest_cases(path: str, argv: list) -> int:
    """--unittest-cases <JSON> <unittest 的参数…>：跑 unittest（慢测优先经 pytest-xdist / testmon 加速），
    每个用例的用时写进 JSON，输出与 python -m unittest 末行与退出码一致。"""
    import unittest
    # 临时测试仓库统一关闭全局 core.fsmonitor，避免每次 git 阻塞在监视进程（约 0.7～2.5 s/次）。
    if 'GIT_CONFIG_COUNT' not in os.environ:
        os.environ['GIT_CONFIG_COUNT'] = '1'
        os.environ['GIT_CONFIG_KEY_0'] = 'core.fsmonitor'
        os.environ['GIT_CONFIG_VALUE_0'] = 'false'
    common.setup_stdio()
    cpu.apply('pcore')
    fast_rc = _try_pytest_cases(path, argv)
    if fast_rc is not None:
        return fast_rc
    cases: list = []

    class Timed(unittest.TextTestResult):
        """默认的结果类只判通过与否：这里另记每个用例的墙钟。subTest 不另算一条，计入所在用例。"""

        def startTest(self, test):
            super().startTest(test)
            self._t0 = time.monotonic()
            self._status = 'PASS'

        def stopTest(self, test):
            seconds = getattr(test, 'case_seconds', None)
            if seconds is None:
                seconds = time.monotonic() - self._t0
            cases.append({'name': test.id(), 'seconds': round(seconds, 2), 'status': self._status})
            super().stopTest(test)

        def addSuccess(self, test):
            self._status = 'PASS'
            super().addSuccess(test)

        def addFailure(self, test, err):
            self._status = 'FAIL'
            super().addFailure(test, err)

        def addError(self, test, err):
            self._status = 'ERROR'
            super().addError(test, err)

        def addSkip(self, test, reason):
            self._status = 'SKIP'
            super().addSkip(test, reason)

        def addExpectedFailure(self, test, err):
            self._status = 'XFAIL'
            super().addExpectedFailure(test, err)

        def addUnexpectedSuccess(self, test):
            self._status = 'XPASS'
            super().addUnexpectedSuccess(test)

    prog = unittest.main(module=None, argv=['host-ci', *argv], exit=False,
                         testRunner=unittest.TextTestRunner(resultclass=Timed))
    common.write_text(Path(path), json.dumps({'schema': 1, 'cases': cases}, ensure_ascii=False) + '\n')
    return 0 if prog.result.wasSuccessful() else 1


def short_diag(root: Path, line: str) -> str:
    """cl 的一条诊断 -> '<仓库相对路径>(<行>): <warning|error> <码>'；仓库外的路径原样保留，没有路径的写 'cl: <…>'。"""
    s = line.strip()
    m = DIAG_LINE_RE.match(s)
    if not m:
        d = DIAG_RE.search(s)
        return f'cl: {d.group(0)}' if d else s[:120]
    path = os.path.normpath(m.group('path').strip())
    top = os.path.normcase(str(root)) + os.sep
    if os.path.normcase(path).startswith(top):
        path = os.path.relpath(path, root)
    return f"{path.replace(os.sep, '/')}({m.group('line')}): {m.group('what')}"


@dataclass(frozen=True)
class KnownWarning:
    file: str       # 仓库相对、/ 分隔
    code: str       # 告警码，如 C6385
    function: str   # 告警所在的函数（cl 写的 .nativecodeanalysis.xml 的 FUNCTION）
    count: int      # 去重后最多几条：同一文件、告警码与函数下不同行号的告警各算一条
    why: str        # 判定与理由


@dataclass(frozen=True)
class BaselineWarning:
    file: str       # 仓库相对、/ 分隔
    code: str       # 告警码，如 C6385
    function: str   # 告警所在的函数（cl 写的 .nativecodeanalysis.xml 的 FUNCTION）
    count: int      # 去重后最多几条：同一文件、告警码与函数下不同行号的告警各算一条


def _load_analyze_rows(root: Path, rel: str, pattern: re.Pattern, make, shape: str) -> tuple[list, str]:
    """已知告警表与存量基线的共同读法：# 开头的行与空行不算，按 pattern 逐行解析并由 make(m) 造条目
    （含 file、code、function、count）。文件不在时为空表。返回 (条目, 出错原因)；格式不对或同一
    (文件, 告警码, 函数) 写了两行时写明行号。"""
    p = root / rel
    if not p.is_file():
        return [], ''
    out, keys = [], {}
    for n, line in enumerate(_read(p).splitlines(), 1):
        s = line.strip()
        if not s or s.startswith('#'):
            continue
        m = pattern.match(s)
        if not m or int(m['count']) < 1:
            return [], f'{rel} line {n}: expected "{shape}", got {s[:80]!r}'
        k = make(m)
        key = (k.file.lower(), k.code, k.function)
        if key in keys:
            return [], f'{rel} line {n}: {k.file} {k.code} {k.function} is already on line {keys[key]}'
        keys[key] = n
        out.append(k)
    return out, ''


def load_known(root: Path) -> tuple[list, str]:
    """已知告警表 ANALYZE_KNOWN：每行 '<文件> <告警码> <函数> <条数> <判定与理由>'，# 开头的行与空行不算。
    文件不在时为空表。返回 (条目, 出错原因)；格式不对或同一 (文件, 告警码, 函数) 写了两行时写明行号。"""
    return _load_analyze_rows(
        root, ANALYZE_KNOWN, KNOWN_RE,
        lambda m: KnownWarning(m['file'].replace('\\', '/'), m['code'].upper(), m['func'], int(m['count']), m['why']),
        '<file> <code> <function> <count> <reason>')


def load_baseline(root: Path) -> tuple[list, str]:
    """存量告警基线 ANALYZE_BASELINE：每行 '<文件> <告警码> <函数> <条数>'（不写行号与理由），# 开头的行与空行不算。
    文件不在时为空表。返回 (条目, 出错原因)；格式不对或同一 (文件, 告警码, 函数) 写了两行时写明行号。"""
    return _load_analyze_rows(
        root, ANALYZE_BASELINE, BASELINE_RE,
        lambda m: BaselineWarning(m['file'].replace('\\', '/'), m['code'].upper(), m['func'], int(m['count'])),
        '<file> <code> <function> <count>')


def analyze_sources(root: Path) -> list[str]:
    """host-ci 会以 /analyze 编译的全部源文件：driver/ 下的直接 .c 文件（不含子目录），与 compile_item 同一口径。"""
    drv = root / 'driver'
    if not drv.is_dir():
        return []
    return sorted(f'driver/{p.name}' for p in drv.iterdir()
                  if p.is_file() and re.fullmatch(r'[^/]+\.c', p.name, re.I))


def analyze_functions(xml_path: Path) -> dict:
    """cl /analyze 写在目标文件旁的 <名字>.nativecodeanalysis.xml -> {(规范化的完整路径, 行, 'C<码>'): 函数名}。
    文本日志里的告警行不写函数名，按路径、行与告警码到这里查。文件不在或读不出时为空表。"""
    try:
        top = ET.parse(xml_path).getroot()
    except (OSError, ET.ParseError):
        return {}
    out = {}
    for d in top.iter('DEFECT'):
        sfa = d.find('SFA')
        if sfa is None:
            continue
        path = os.path.join(sfa.findtext('FILEPATH', ''), sfa.findtext('FILENAME', ''))
        line, code = sfa.findtext('LINE', '').strip(), d.findtext('DEFECTCODE', '').strip()
        if line.isdigit() and code.isdigit():
            out[(os.path.normcase(os.path.normpath(path)), int(line), f'C{code}')] = d.findtext('FUNCTION', '').strip()
    return out


def _repo_rel(root: Path, path: str) -> str:
    path = os.path.normpath(path.strip())
    if os.path.normcase(path).startswith(os.path.normcase(str(root)) + os.sep):
        path = os.path.relpath(path, root)
    return path.replace(os.sep, '/')


def _collect_analyze(root: Path, run_dir: Path, analyze_logs: list) -> tuple[dict, int, int, list, str]:
    """读完 compile-kernel-one.ps1 为每个文件写的日志与 .nativecodeanalysis.xml，按 short_diag 去重汇总。
    返回 (seen, lines_bad, files_bad, non_zero, err)。头文件告警按其自身路径归属，多源文件报出只算一条。"""
    seen: dict = {}
    lines_bad, files_bad = 0, 0
    non_zero: list = []
    for rel in analyze_logs:
        p = run_dir / rel
        name = Path(rel).stem
        if not p.is_file():
            return {}, 0, 0, [], f'no cl log {rel}'
        lines = _read(p).splitlines()
        code = lines[1].strip() if len(lines) > 1 else ''
        if not re.fullmatch(r'exit -?\d+', code):
            return {}, 0, 0, [], f'{rel}: cl did not run'
        if code != 'exit 0':
            non_zero.append(f'{rel} ({code})')
        bad = [s for s in lines[2:] if DIAG_RE.search(s) and not ('D9025' in s and 'analyze' in s)]
        if code != 'exit 0' and not bad:
            bad = [f'cl: {code} without a warning/error line']
        if bad:
            files_bad += 1
            lines_bad += len(bad)
        funcs = analyze_functions(p.with_suffix('.nativecodeanalysis.xml'))
        for s in bad:
            e = seen.setdefault(short_diag(root, s), {'files': [], 'key': None, 'file': '', 'code': '', 'func': '',
                                                      'over': '', 'is_error': False})
            e['files'].append(name)
            m = DIAG_LINE_RE.match(s.strip())
            if m and (e['key'] is None or not e['func']):
                parts = m['what'].split()
                c = parts[-1]
                fn = funcs.get((os.path.normcase(os.path.normpath(m['path'].strip())), int(m['line']), c), '')
                relp = _repo_rel(root, m['path'])
                e['file'] = relp
                e['code'] = c
                e['func'] = fn
                e['key'] = (relp.lower(), c, fn)
                e['is_error'] = parts[0].lower() == 'error'
    return seen, lines_bad, files_bad, non_zero, ''


def judge_analyze(root: Path, run_dir: Path, it: Item, known: list | None = None,
                  baseline: list | None = None) -> tuple:
    """--analyze：按 compile-kernel-one.ps1 每个文件的日志复判（第 2 行 'exit <码>'，其后是 cl 的输出）。
    返回 (通过与否, 一句结论, 不通过的诊断, 已知告警表/基线放过的诊断, 说明)；诊断按 short_diag 去重，每条写
    '<诊断>[ <函数>] (<出现它的文件名>…)'，同一个头文件里的告警由多个源文件报出时只算一条。函数取自 cl 写的
    <名字>.nativecodeanalysis.xml。已知告警表（known，缺省读 ANALYZE_KNOWN）与存量基线（baseline，缺省读
    ANALYZE_BASELINE）合起来按 (文件, 告警码, 函数) 放过不超过条数的告警；两表同时命中同一组时允许条数取较大值、
    计数不重复；超过条数或未登记的新组判 FAIL 并在诊断末尾写明期望、实际与改法。告警变少或消失时写说明（只提示、
    不阻断），只列本次编的源文件或它们包含的头文件里的条目。"""
    if known is None:
        known, err = load_known(root)
        if err:
            return False, err, [], [], []
    if baseline is None:
        baseline, err = load_baseline(root)
        if err:
            return False, err, [], [], []
    seen, lines_bad, files_bad, _, err = _collect_analyze(root, run_dir, it.analyze_logs)
    if err:
        return False, err, [], [], []
    groups: dict = {}
    for d, e in seen.items():
        if e['func']:
            groups.setdefault(e['key'], []).append(d)
    known_map = {(k.file.lower(), k.code, k.function): k for k in known}
    base_map = {(b.file.lower(), b.code, b.function): b for b in baseline}
    passed, notes = set(), []
    known_passed, base_passed = 0, 0
    covered = _analyzed_files(root, it.analyze_srcs) if (known or baseline) else {}
    fix_hint = f'fix: resolve the warning or document a false positive in {ANALYZE_KNOWN}'
    for key in dict.fromkeys([*known_map, *base_map]):
        k = known_map.get(key)
        b = base_map.get(key)
        hits = groups.get(key, [])
        k_cnt = k.count if k else 0
        b_cnt = b.count if b else 0
        allowed = max(k_cnt, b_cnt)
        src = 'known+baseline' if (k and b) else ('known' if k else 'baseline')
        if len(hits) > allowed:
            for d in hits:
                seen[d]['over'] = f' [{src} count {allowed} exceeded: expected <= {allowed}, actual {len(hits)}; {fix_hint}]'
        elif hits:
            passed.update(hits)
            kh = min(len(hits), k_cnt)
            known_passed += kh
            base_passed += len(hits) - kh
            if k and len(hits) < k.count:
                notes.append(f'{ANALYZE_KNOWN}: {k.file} {k.code} {k.function} reported {len(hits)} of the {k.count} allowed; '
                             f'lower the count')
            if b:
                if k and len(hits) <= k.count:
                    notes.append(f'{ANALYZE_BASELINE}: {b.file} {b.code} {b.function} is already covered by '
                                 f'{ANALYZE_KNOWN} ({k.count} allowed); delete the entry from {ANALYZE_BASELINE}')
                elif len(hits) < b.count:
                    notes.append(f'{ANALYZE_BASELINE}: {b.file} {b.code} {b.function} reported {len(hits)} of the '
                                 f'{b.count} allowed; lower the count in {ANALYZE_BASELINE}')
        elif covered.get(key[0]):
            cov = covered[key[0]]
            if k:
                notes.append(f'{ANALYZE_KNOWN}: {k.file} {k.code} {k.function} not reported although {cov} analyzed file(s) '
                             f'contain it; delete the entry if it no longer occurs')
            if b:
                notes.append(f'{ANALYZE_BASELINE}: {b.file} {b.code} {b.function} not reported although {cov} analyzed file(s) '
                             f'contain it; delete the entry from {ANALYZE_BASELINE}')
    for key, hits in groups.items():
        if key not in known_map and key not in base_map:
            for d in hits:
                seen[d]['over'] = f' [unlisted: expected 0, actual {len(hits)}; {fix_hint}]'

    def show(d):
        e = seen[d]
        return f'{d}{" " + e["func"] if e["func"] else ""} ({", ".join(dict.fromkeys(e["files"]))}){e["over"]}'
    diags = [show(d) for d in seen if d not in passed]
    knowns = [show(d) for d in seen if d in passed]
    n = len(it.analyze_logs)
    if not diags:
        if not knowns:
            return True, f'{n} file(s), /analyze clean', [], [], notes
        if known_passed and base_passed:
            return True, (f'{n} file(s), /analyze: {len(knowns)} allowed warning(s) '
                          f'({known_passed} known, {base_passed} baseline), no other'), [], knowns, notes
        if known_passed:
            return True, f'{n} file(s), /analyze: {len(knowns)} known warning(s) ({ANALYZE_KNOWN}), no other', [], knowns, notes
        return True, f'{n} file(s), /analyze: {len(knowns)} baseline warning(s) ({ANALYZE_BASELINE}), no other', [], knowns, notes
    base_part = f', {base_passed} baseline' if base_passed else ''
    return False, (f'{lines_bad} warning/error line(s) in {files_bad} of {n} file(s), {len(seen)} distinct, '
                   f'{known_passed} known{base_part}, first: {diags[0]}'), diags, knowns, notes


def build_analyze_baseline(root: Path, run_dir: Path, analyze_logs: list,
                           known: list | None = None) -> tuple[list, str]:
    """从全量 /analyze 日志与 .nativecodeanalysis.xml 汇总存量基线条目（排除已被已知告警表完全覆盖的组）。"""
    if known is None:
        known, err = load_known(root)
        if err:
            return [], err
    seen, _, _, non_zero, err = _collect_analyze(root, run_dir, analyze_logs)
    if err:
        return [], err
    if non_zero:
        return [], f'cl exited non-zero for {len(non_zero)} file(s): {", ".join(non_zero[:5])}'
    bad_diags = [d for d, e in seen.items() if e['is_error'] or not e['func']]
    if bad_diags:
        return [], f'{len(bad_diags)} diagnostic(s) without function name or with error, first: {bad_diags[0]}'
    groups: dict = {}
    file_case: dict = {}
    for d, e in seen.items():
        key = e['key']
        groups.setdefault(key, []).append(d)
        file_case.setdefault(key, e['file'])
    known_map = {(k.file.lower(), k.code, k.function): k for k in known}
    entries = []
    for key, hits in groups.items():
        k = known_map.get(key)
        if k is not None and len(hits) <= k.count:
            continue
        entries.append(BaselineWarning(file_case[key], key[1], key[2], len(hits)))
    entries.sort(key=lambda e: (e.file.lower(), e.code, e.function))
    return entries, ''


def format_analyze_baseline(entries: list) -> str:
    """把存量基线条目格式化为 ANALYZE_BASELINE 文件内容（UTF-8 无 BOM，LF）。"""
    head = [
        '# host-ci.py --analyze 的存量告警基线：tools/ci/host-ci.py 与 analyze-known.txt 合起来放过存量，只拦截新增或超出条数的告警。',
        '# 每行：<仓库相对路径> <告警码> <函数> <条数>，不写行号与理由，按路径、告警码、函数排序。',
        '# 仅作棘轮缩减：修掉告警后删减对应行，不要为新增告警加行；规则与全量重生成命令见',
        '# docs/testing/conformance/static-analysis/README.md 的"已知告警表"一节：',
        '#   python -I tools/ci/host-ci.py --analyze-baseline',
    ]
    body = [f'{e.file} {e.code} {e.function} {e.count}' for e in entries]
    return '\n'.join(head + body) + '\n'


def generate_analyze_baseline(root: Path, out) -> int:
    """--analyze-baseline：把 host-ci 会以 /analyze 编的全部 driver/*.c 编译一遍，按日志与 XML 生成 ANALYZE_BASELINE。"""
    known, err = load_known(root)
    if err:
        return out.finish(1, f'HOST-CI: BASELINE FAIL ({err})')
    srcs = analyze_sources(root)
    if not srcs:
        return out.finish(1, 'HOST-CI: BASELINE FAIL (no driver/*.c sources found)')
    if not (root / KERNEL_ONE).is_file():
        return out.finish(1, f'HOST-CI: BASELINE FAIL ({KERNEL_ONE} not found)')
    pwsh = shutil.which('pwsh')
    if not pwsh:
        return out.finish(1, 'HOST-CI: BASELINE FAIL (pwsh not found on PATH)')
    run_dir = new_run_dir(root)
    out.log_path = run_dir / 'host-ci.log'
    kdir = run_dir / 'kernel-one'
    compile_log = run_dir / 'analyze-baseline-compile.log'
    cmd = [pwsh, '-NoProfile', '-File', KERNEL_ONE, *srcs, '-OutDir', kdir.as_posix()]
    env = dict(os.environ)
    env['_CL_'] = f'{env["_CL_"]} {ANALYZE_CL}' if env.get('_CL_') else ANALYZE_CL
    t0 = time.monotonic()
    cpu.apply('all')

    def _run_compile() -> None:
        with open(compile_log, 'wb') as fh:
            subprocess.run(cmd, cwd=root, env=env, stdout=fh, stderr=subprocess.STDOUT)

    if _HEAVY_AVAILABLE:
        try:
            with heavy.acquire(f'{root.name} gw test --analyze-baseline', ' '.join(cmd), slot=True, root=root,
                               weight=heavy.infer_weight(' '.join(cmd))):
                _run_compile()
        except heavy.Timeout as e:
            return out.finish(1, f'HOST-CI: BASELINE FAIL ({e})')
    else:
        _run_compile()
    secs = round(time.monotonic() - t0, 1)
    logs = [f'kernel-one/{Path(s).stem}.log' for s in srcs]
    entries, err = build_analyze_baseline(root, run_dir, logs, known)
    if err:
        out.add(f'compile log: {common.rel(compile_log, root)}')
        return out.finish(1, f'HOST-CI: BASELINE FAIL ({err})')
    target = root / ANALYZE_BASELINE
    common.write_text(target, format_analyze_baseline(entries))
    n_files = len({e.file.lower() for e in entries})
    n_warns = sum(e.count for e in entries)
    out.add(f'compiled {len(srcs)} source(s) with /analyze in {secs:.1f} s; logs {common.rel(run_dir, root)}/')
    out.add(f'wrote {ANALYZE_BASELINE}: {len(entries)} group(s), {n_warns} warning(s) across {n_files} file(s)')
    out.data(baseline=ANALYZE_BASELINE, sources=len(srcs), groups=len(entries), warnings=n_warns, files=n_files,
             seconds=secs, run_dir=common.rel(run_dir, root))
    return out.finish(0, f'HOST-CI: BASELINE ({len(entries)} group(s), {n_warns} warning(s) across {n_files} file(s) '
                         f'from {len(srcs)} source(s); {ANALYZE_BASELINE})')


def _analyzed_files(root: Path, srcs: list) -> dict:
    """本次编的源文件与它们逐层包含的头文件 -> 含有它的源文件数（小写的仓库相对路径）。"""
    names: dict = {}
    count: dict = {}
    for s in srcs:
        for f in Closure(root, ('driver',), names).files([root / s]):
            count[f] = count.get(f, 0) + 1
    return count


def _slug(name: str) -> str:
    return re.sub(r'[^A-Za-z0-9._-]+', '-', name).strip('-')[:60] or 'item'


def new_run_dir(root: Path) -> Path:
    base = root / 'tmp' / 'ci-host'
    stamp = time.strftime('%Y%m%d-%H%M%S')
    for n in range(1, 100):
        d = base / (stamp if n == 1 else f'{stamp}-{n}')
        try:
            d.mkdir(parents=True)
            return d
        except FileExistsError:
            continue
    raise RuntimeError(f'cannot create a run directory under {base}')


def _item_cpu_policy(it: Item) -> str:
    """按项类型分配混合核策略：原生并行编译与含 C 编译的主机自测走全核 HighQoS，脚本与单测集中到大核 HighQoS。"""
    if it.kind in ('compile', 'build', 'mesa', 'arch', 'host'):
        return 'all'
    return 'pcore'


def _run_one(root: Path, run_dir: Path, n: int, it: Item, skip: set, pwsh, suffix: str = '', say=None,
             deadline: tuple | None = None, runtime_env: dict | None = None) -> dict:
    """运行一项，返回它在报告里的一条。日志是运行目录里的 <序号>-<项名><suffix>.log。heavy 与 lock_dir 的项先取全机
    名额与目录锁（取不到时经 say 打印等待行并等待），秒数从取到之后算起，等待的秒数另记 heavy_wait。"""
    case_file = it.case_file(f'{n:02d}' + ('-alone' if suffix else ''))
    cmd = it.command(run_dir.as_posix(), case_file)
    rec = {'name': it.name, 'kind': it.kind, 'command': cmd, 'why': it.why, 'status': 'SKIP', 'exit': None,
           'seconds': 0.0, 'alone': False, 'case_source': '', 'case_count': 0, 'cases': [],
           'last_line': '', 'log': '', 'note': it.note}
    if it.kind in skip:
        rec['note'] = '; '.join(x for x in (it.note, 'skipped by --skip') if x)
        return rec
    if it.skip_why:
        rec['note'] = '; '.join(x for x in (it.note, it.skip_why) if x)
        return rec
    if it.unavailable:
        rec['note'] = '; '.join(x for x in (it.note, f'not run: {it.unavailable}') if x)
        return rec
    if it.missing:
        rec.update(status='FAIL', last_line=f'not run: {it.missing}')
        return rec
    if it.probe:
        why = it.probe()
        if why:
            rec['note'] = '; '.join(x for x in (it.note, f'not run: {why}') if x)
            return rec
    if it.exe == 'builtin' and it.name == 'comment-diff':
        log = run_dir / f'{n:02d}-{_slug(it.name)}{suffix}.log'
        rec['log'] = common.rel(log, root)
        t0 = time.monotonic()
        ok, lines = run_comment_diff(root, it.argv[0], it.argv[1:])
        t1 = time.monotonic()
        common.write_text(log, '\n'.join(lines) + '\n')
        rec.update(exit=0 if ok else 1, seconds=round(t1 - t0, 1), _span=(t0, t1),
                   last_line=lines[-1] if lines else '', status='PASS' if ok else 'FAIL')
        if not ok:
            rec['last_line'] = (f'{rec["last_line"]} (expected comment-only change with all files same; '
                                f'fix: revert unintended code change or pass --skip-item comment-diff if intentional)')
        return rec
    exe = pwsh if it.exe == 'pwsh' else sys.executable
    if not exe:
        rec.update(status='FAIL', last_line='not run: pwsh not found on PATH')
        return rec
    env = dict(os.environ)
    if runtime_env:
        env.update(runtime_env)
    for k, v in it.env.items():
        env[k] = f'{env[k]} {v}' if env.get(k) else v
    # 慢测名单里的文件见到它就放行整份运行：本脚本按改动选中的项整份运行是有意的，名额另管同时运行的数目
    env[SLOW_OK_ENV] = '1'
    if not _HEAVY_AVAILABLE or not (it.heavy or it.lock_dir):
        return _run_cmd(root, run_dir, n, it, rec, exe, case_file, env, suffix, deadline)
    try:
        held = heavy.acquire(f'{root.name} gw test {it.name}', ' '.join(cmd), dirs=[it.lock_dir] if it.lock_dir else [],
                             slot=it.heavy, root=root, say=say, weight=heavy.infer_weight(' '.join(cmd)))
    except ValueError as e:  # GPUWIN_HEAVY_SLOTS 写错
        rec.update(status='FAIL', last_line=f'not run: {e}')
        return rec
    with held:
        rec['heavy_wait'] = round(held.waited, 1)
        return _run_cmd(root, run_dir, n, it, rec, exe, case_file, {**env, **held.env}, suffix, deadline)


def hang_deadline(it: Item, last: dict | None) -> tuple | None:
    """单项挂住的上限：(秒数, 上一次 PASS 的秒数)。last 为 None（不比上一次，例如单测直接调用 run_items）且没设
    GPUWIN_TEST_HANG_SECONDS 时不设上限。"""
    forced = os.environ.get(HANG_ENV, '').strip()
    prev = (last or {}).get(cache_key(it)) or {}
    try:
        p = float(prev.get('seconds') or 0)
    except (TypeError, ValueError):
        p = 0.0
    if forced:
        return float(forced), p
    if last is None:
        return None
    if p <= 0:
        return float(HANG_NEW_SECONDS), p
    return min(float(HANG_MAX_SECONDS), max(float(HANG_MIN_SECONDS), HANG_RATIO * p)), p


def _kill_tree(p: subprocess.Popen, fired: threading.Event) -> None:
    """结束 p 与它起的子进程。Windows 上 taskkill /T 按父进程号连带结束，p.kill() 只结束 p 自己，pwsh 与 bash 起的
    下一层会留成孤儿。"""
    fired.set()
    try:
        if os.name == 'nt' and p.poll() is None:
            subprocess.run(['taskkill', '/T', '/F', '/PID', str(p.pid)], capture_output=True, timeout=5)
    except (OSError, subprocess.TimeoutExpired):
        pass
    finally:
        if p.poll() is None:
            p.kill()


def _run_cmd(root: Path, run_dir: Path, n: int, it: Item, rec: dict, exe: str, case_file: str, env: dict,
             suffix: str, deadline: tuple | None = None) -> dict:
    """_run_one 的后半：起命令、记日志与逐用例用时、判定。deadline 见 hang_deadline：到时没结束的连同子进程结束，判
    FAIL，末行写 TEST-HANG。"""
    cmd = rec['command']
    if it.kind == 'check' and '{run}/check-paths.txt' in it.argv:
        common.write_text(run_dir / 'check-paths.txt', ''.join(x + '\n' for x in it.paths_file))
    log = run_dir / f'{n:02d}-{_slug(it.name)}{suffix}.log'
    rec['log'] = common.rel(log, root)
    before = mesa_out_names(root) if it.build_dir else set()
    t0 = time.monotonic()
    arrivals: list = []
    fired = threading.Event()
    timer = None
    policy = _item_cpu_policy(it)
    try:
        if case_file:
            # Python 单测：命令自己写逐用例用时，输出直接进日志（不经管道，与单独运行时一样快）
            with open(log, 'wb') as fh:
                p = subprocess.Popen([exe, *cmd[1:]], cwd=root, stdout=fh, stderr=subprocess.STDOUT, env=env)
                cpu.apply(policy, pid=p.pid)
                if deadline:
                    timer = threading.Timer(deadline[0], _kill_tree, (p, fired))
                    timer.daemon = True
                    timer.start()
                rec['exit'] = p.wait()
        else:
            # 其余项按输出行到达的时刻估逐用例用时（见文件头的 case_source 一条）
            p = subprocess.Popen([exe, *cmd[1:]], cwd=root, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env)
            cpu.apply(policy, pid=p.pid)
            if deadline:
                timer = threading.Timer(deadline[0], _kill_tree, (p, fired))
                timer.daemon = True
                timer.start()
            with open(log, 'wb') as fh:
                for raw in p.stdout:
                    fh.write(raw)
                    arrivals.append((time.monotonic(), raw))
            p.stdout.close()
            rec['exit'] = p.wait()
    except OSError as e:
        rec['last_line'] = f'not run: cannot start {cmd[0]}: {e}'
        rec['status'] = 'FAIL'
        return rec
    finally:
        if timer is not None:
            timer.cancel()
    t1 = time.monotonic()
    rec['seconds'] = round(t1 - t0, 1)
    rec['_span'] = (t0, t1)
    if fired.is_set():
        line = (f'TEST-HANG: killed after {deadline[0]:.0f} s with its child processes (last pass {deadline[1]:.0f} s): '
                f'a hang or a performance regression; find out which before running it again')
        with open(log, 'ab') as fh:
            fh.write(('\n' + line + '\n').encode('utf-8'))
        rec.update(status='FAIL', last_line=line, hang={'limit': deadline[0], 'last_pass': deadline[1]})
        return rec
    if case_file:
        cases = read_cases(run_dir / case_file)
        rec['case_source'] = 'unit' if cases else ''
    else:
        cases = line_cases(arrivals, t0)
        rec['case_source'] = 'line' if cases else ''
    rec['case_count'] = len(cases)
    rec['cases'] = top_cases(cases)
    rec['last_line'] = last_line(log)
    ok = rec['exit'] == 0
    if ok and case_file and not any(c.get('status') not in ('SKIP', 'XFAIL') for c in cases):
        rec.update(status='SKIP', note='all selected cases skipped' if cases else 'no matching cases ran',
                   not_run='skipped' if cases else 'empty-selection')
        return rec
    if it.analyze_logs:
        ok, why, diags, knowns, more = judge_analyze(root, run_dir, it)
        rec['note'] = f'{it.note}; {why}'
        rec['diagnostics'] = diags
        rec['known_diagnostics'] = knowns
        rec['_notes'] = more
    if it.build_dir:
        moved, size, err = take_mesa_out(root, run_dir, before, it.build_dir)
        if moved:
            rec['mesa_out'] = {'moved': moved, 'bytes': size, 'to': common.rel(run_dir / 'mesa-out', root)}
        if err:
            rec['_notes'] = [err]
    if it.name == 'comment-diff' and not ok:
        rec['last_line'] = (f'{rec["last_line"]} (expected comment-only change with all files same; '
                            f'fix: revert unintended code change or pass --skip-item comment-diff if intentional)')
    rec['status'] = 'PASS' if ok else 'FAIL'
    return rec


# ---- 结果缓存 --------------------------------------------------------------------------------------------------
#
# 指纹由三部分组成，做法照 tools/pkg/build-total.sh 的输入指纹：文件的哈希用 git hash-object 取（按 git 规范化的内容，
# 含未提交的改动，未跟踪的文件按内容算），另加命令行与工具版本行。文件清单不是"这次改了哪些"，而是"这一项读哪些"：
# 选测表按文件展开（目录前缀与 leaf）、主机自测取它的依赖闭包、compile 一项取改动的 .c 与它们逐层包含的头。因此两次
# 运行的改动集合可以不同，只要这一项读到的文件内容一样，结论就一样。指纹漏一项就是一次假 PASS，所以 test_host_ci.py
# 逐项核对三个组成：每个输入文件的内容、命令行（含环境变量）、每条工具版本行。

def _git_out(root: Path, *args: str, data: bytes = b'') -> bytes:
    """git 的原始输出：要有 -z 的分隔与 hash-object 的标准输入，common.git 只回去掉行尾的文本。"""
    cmd = ['git', '-C', str(root), *args]
    try:
        p = subprocess.run(cmd, input=data, capture_output=True)
    except OSError as e:
        raise common.GitError(f'cannot run git: {e}') from e
    if p.returncode != 0:
        raise common.GitError(f"{' '.join(cmd)} exited {p.returncode}: "
                              f"{p.stderr.decode('utf-8', 'replace').strip()}")
    return p.stdout


def ignored_dirs(root: Path, dirs) -> list:
    """这些目录前缀里被 .gitignore 排除的那些（例如 ref/ 下的参考源码）：它们不入库，同样是自测的输入。"""
    names = sorted({d for d in dirs if d})
    if not names:
        return []
    p = subprocess.run(['git', '-C', str(root), 'check-ignore', '--stdin'],
                       input=''.join(d + '\n' for d in names).encode('utf-8'), capture_output=True)
    # 退出码 1 表示一个也没命中，不是错误
    if p.returncode not in (0, 1):
        raise common.GitError(f'git check-ignore exited {p.returncode}: '
                              f"{p.stderr.decode('utf-8', 'replace').strip()}")
    return [x for x in p.stdout.decode('utf-8', 'replace').splitlines() if x.strip()]


def repo_files(root: Path, dirs=()) -> set:
    """仓库里现有的文件（已跟踪、未跟踪、未被忽略的），小写、/ 分隔。另加 dirs 里被 .gitignore 排除的目录在磁盘上的
    文件（ref/ 下这类参考头文件）；工作树里删掉而索引里还在的不算。"""
    out = _git_out(root, 'ls-files', '-z', '--cached', '--others', '--exclude-standard')
    files = {x.lower() for x in out.decode('utf-8', 'replace').split('\0') if x}
    deleted = _git_out(root, 'ls-files', '-d', '-z')
    files -= {x.lower() for x in deleted.decode('utf-8', 'replace').split('\0') if x}
    for d in ignored_dirs(root, dirs):
        base = root / d
        if base.is_dir():
            files.update(p.relative_to(root).as_posix().lower() for p in base.rglob('*') if p.is_file())
    return files


def table_files(index: set, prefixes, leaf: str = '', exts: tuple = ()) -> set:
    """一行选测表读的文件：以 / 结尾的前缀是目录（其中的全部文件），其余按整个路径比较，leaf 另按文件名。"""
    out = set()
    for p in prefixes:
        pl = p.lower()
        if p.endswith('/'):
            d = pl.rstrip('/') + '/'
            out.update(f for f in index if f.startswith(d) and (not exts or f.endswith(exts)))
        elif pl in index:
            out.add(pl)
    if leaf:
        out.update(f for f in index if f.rsplit('/', 1)[-1] == leaf.lower())
    return out


def candidate_dirs(it: Item) -> tuple:
    """这一项可能读到的目录前缀：只用来查哪些目录被 .gitignore 排除（见 repo_files）。"""
    row = it.table
    if isinstance(row, PyTest):
        return tuple(p for p in row.prefixes if p.endswith('/'))
    if isinstance(row, HostTest):
        return tuple(p for p in row.extra if p.endswith('/'))
    if row is not None:
        return tuple(p for p in row.prefixes if p.endswith('/'))
    if it.kind == 'check':
        return tuple(p for p in CHECK_INPUTS if p.endswith('/'))
    return ()


def item_files(root: Path, it: Item, index: set) -> set | None:
    """这一项读的全部文件（小写、仓库相对）。分不出时返回 None，这一项不缓存：输入不是从选测表展开来的（mesa、arch 是
    整棵 mesa 树与构建目录），或表里找不到它的行（临时仓库里的桩）。"""
    files = table_files(index, TOOL_SELF)
    row = it.table
    if isinstance(row, PyTest):
        return files | table_files(index, (f'tools/test/{row.file}', *row.prefixes))
    if isinstance(row, HostTest):
        # 选中它的全部文件都算输入：依赖闭包、按目录取的源文件、另记的目录，以及改动时选中全部主机自测的三份文件
        # （编译环境导入脚本改了，每个主机自测的行为都可能变）
        return (files | table_files(index, row.extra) | table_files(index, ALL_HOST_TRIGGERS)
                | glob_files(index, row.sources) | {f for f in row.deps if f in index})
    if row is not None:
        if it.name == 'test-board-run' and '-SpecsOnly' in it.argv:
            specs = {f.lower() for f in it.covers if f.lower() in index}
            return files | table_files(index, (row.script, *BOARD_CHECKS_LIBS, 'ARCHITECTURE.md')) | specs
        return files | table_files(index, (row.script, *row.prefixes), row.leaf, row.exts)
    if it.kind == 'check':
        if it.name in STATIC_GATE_NAMES:
            return None                     # 几秒的事；输入是整个 driver/ 与工具版本，不缓存
        if it.name == 'fmtcheck':
            return (files | table_files(index, (FMTCHECK,)) | glob_files(index, (('driver', '*.h'),))
                    | {f.lower() for f in it.argv[1:] if f.lower() in index})
        if it.name == 'comment-diff':
            return files | {f.lower() for f in it.covers if f.lower() in index}
        return files | table_files(index, CHECK_INPUTS) | {f.lower() for f in it.covers if f.lower() in index}
    if it.kind == 'compile':
        if it.name == 'kernel-ltcg':
            return None
        end = it.argv.index('-OutDir') if '-OutDir' in it.argv else len(it.argv)
        srcs = it.argv[1:end]
        got = files | table_files(index, (KERNEL_ONE,))
        got |= Closure(root).files([root / s for s in srcs]) & index
        if it.analyze_logs:
            got |= table_files(index, ANALYZE_INPUTS)
        return got
    return None


def blob_hashes(root: Path, paths) -> dict:
    """这些文件按 git 规范化的内容哈希（git hash-object --stdin-paths）：与检出时的换行转换无关，含未提交的改动、
    未跟踪的文件按内容算。与 tools/pkg/build-total.sh 取 ABI 头指纹的做法相同。"""
    names = sorted(paths)
    if not names:
        return {}
    out = _git_out(root, 'hash-object', '--stdin-paths', data=''.join(n + '\n' for n in names).encode('utf-8'))
    hashes = out.decode('utf-8', 'replace').split()
    if len(hashes) != len(names):
        raise common.GitError(f'git hash-object gave {len(hashes)} hash(es) for {len(names)} file(s)')
    return dict(zip(names, hashes))


# ---- 结果缓存（多指纹 LRU + 可选 orjson 加速）----------------------------------------------------------------
try:
    import orjson as _orjson
except ImportError:
    _orjson = None

# 每个 kind|name 保留的最近 PASS 指纹数：防止多工作树并发写 cache.json 时互相覆盖。
CACHE_HISTORY_MAX = 128


def _json_loads(raw: bytes | str):
    if _orjson is not None:
        return _orjson.loads(raw)
    if isinstance(raw, bytes):
        raw = raw.decode('utf-8')
    return json.loads(raw)


def _json_dumps_book(obj: dict) -> str:
    if _orjson is not None:
        return _orjson.dumps(obj, option=_orjson.OPT_INDENT_2 | _orjson.OPT_SORT_KEYS).decode('utf-8') + '\n'
    return json.dumps(obj, ensure_ascii=False, indent=1, sort_keys=True) + '\n'


def _sha(text: str) -> str:
    # 保持 SHA-256 口径，与其它工作树及既有 cache.json 指纹完全兼容
    return hashlib.sha256(text.encode('utf-8')).hexdigest()


# 探工具版本行的 pwsh 脚本：先打印 pwsh 自身的版本，再导入 vcvars64（缓存目录 test/out/vcvars，与主机自测同一份），
# 取 cl.exe 的版本信息。用 cl.exe 的版本而不是它打印的横幅：横幅与用法行的先后在管道里不稳定，另有一行西里尔之外的
# 编码问题（中文版 cl 的用法行按 GBK 写出）。导入失败时写 cl unknown，全程不进缓存。
PROBE_VERSIONS = (
    "$PSVersionTable.PSVersion.ToString(); "
    'try { '
    # 导入 vcvars64 的脚本取工具所在的那一棵树（它随工具走），缓存目录取被测算的工作树（主机自测把它写在 test/out/ 下）
    "$null = . (Join-Path $env:GPUWIN_HCI_TOOLS 'env-dedup.ps1'); "
    "$null = Import-VcVars64 -CacheDir (Join-Path $env:GPUWIN_HCI_ROOT 'test/out/vcvars'); "
    "$cl = (Get-Command cl -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source; "
    "$vi = (Get-Item -LiteralPath $cl).VersionInfo; "
    "'cl ' + $vi.ProductVersion + ' (' + $vi.FileVersion + ') VCToolsVersion=' + $env:VCToolsVersion "
    "} catch { 'cl unknown (' + $_.Exception.Message + ')' }")
# 导入 vcvars64 的缓存没命中时要运行一次 vcvars64.bat：实测约 15 秒；命中时整个探针约 1～2 秒。
VERSION_TIMEOUT = 300
_VERSIONS: list = []


def _probe_versions(root: Path) -> list:
    lines = [f'python {platform.python_version()}']
    pwsh = shutil.which('pwsh')
    if not pwsh:
        return lines + [f'pwsh {UNKNOWN_VERSION} (pwsh not found on PATH)', f'cl {UNKNOWN_VERSION} (pwsh not found)']
    env = dict(os.environ, GPUWIN_HCI_ROOT=str(root), GPUWIN_HCI_TOOLS=str(TOOLS))
    try:
        p = subprocess.run([pwsh, '-NoProfile', '-NonInteractive', '-Command', PROBE_VERSIONS], capture_output=True,
                           env=env, timeout=VERSION_TIMEOUT)
    except (OSError, subprocess.TimeoutExpired) as e:
        return lines + [f'pwsh {UNKNOWN_VERSION} ({e})', f'cl {UNKNOWN_VERSION}']
    got = [s.strip() for s in p.stdout.decode('utf-8', 'replace').splitlines() if s.strip()]
    ver = next((s for s in got if not s.lower().startswith('cl ')), '')
    cl = next((s for s in got if s.lower().startswith('cl ')), '')
    return lines + [f'pwsh {ver or UNKNOWN_VERSION}', cl or f'cl {UNKNOWN_VERSION}']


def tool_versions(root: Path) -> tuple:
    """python、pwsh 与编译器的版本行。每个进程只探一次（起一次 pwsh、导入 vcvars64 约 1～2 秒）。
    探不到的写 unknown，这时 cache_plan 不缓存任何一项：版本行缺一项，工具链换了也不会让旧结果失效。"""
    if not _VERSIONS:
        _VERSIONS.extend(_probe_versions(root))
    return tuple(_VERSIONS)


def fingerprint(it: Item, files: set, hashes: dict, versions: tuple, root: Path | None = None) -> dict:
    """一项的指纹与它的三个组成：files（全部输入文件）、command（命令行与环境变量）、tools（三条版本行与影响结果的
    环境变量）。三部分的原文都进缓存与报告，整条指纹是它们的 sha256。命令行按 portable 去掉工作树的位置（root 是被测
    工作树）。"""
    listing = '\n'.join(f'{f} {hashes[f]}' for f in sorted(files))
    envs = ' '.join(f'{k}={v}' for k, v in sorted(it.env.items()))
    sets = ' '.join(f'{k}={os.environ.get(k, "")}' for k in FINGERPRINT_ENV)
    parts = {
        'files': f'{len(files)} file(s), sha256 {_sha(listing)}',
        'command': ' '.join(portable(it.command('{run}', it.case_file()), root)) + (f' env {envs}' if envs else ''),
        'tools': '; '.join((*versions, sets)),
    }
    return {'fingerprint': _sha(json.dumps([parts['files'], parts['command'], parts['tools']],
                                           ensure_ascii=False)), 'parts': parts}


def cache_key(it: Item) -> str:
    # gw check --base <ref> 把基线提交放进了项名；归并到同一 LRU 桶，避免 cache.json 随提交号无限膨胀
    # （精确的 --base 参数仍在 fingerprint 的 command 段里，不放松校验口径）。
    if it.kind == 'check' and it.name.startswith('gw check --base '):
        return 'check|gw check --base'
    if it.kind == 'py' and '-k' in it.argv:
        return f'{it.kind}|{it.name}|selected'
    # 只改判据文件时 test-board-run 只核那几份（-SpecsOnly，约 1 秒）：另记一个键，它的用时不当整份运行（约 5 分钟）的
    # 上一次 PASS，否则整份运行的挂住上限按 1 秒算、落到 HANG_MIN_SECONDS，负载高时会被误杀
    if it.name == 'test-board-run' and '-SpecsOnly' in it.argv:
        return f'{it.kind}|{it.name}|specs'
    suffix = '|testmon' if it.kind == 'py' and it.env.get('GPUWIN_TESTMON') == '1' else ''
    return f'{it.kind}|{it.name}{suffix}'


def _cache_lookup(entry: dict | None, fp: str) -> dict | None:
    """在单条目（含顶层最新 PASS 与 history 多指纹表）中查找匹配 fp 的 PASS 记录。"""
    if not isinstance(entry, dict):
        return None
    if entry.get('result') == 'PASS' and entry.get('fingerprint') == fp:
        return entry
    hist = entry.get('history')
    if isinstance(hist, dict):
        sub = hist.get(fp)
        if isinstance(sub, dict) and sub.get('result') == 'PASS':
            return sub
    return None


def _cache_merge_entry(old: dict | None, rec: dict) -> dict:
    """合并同一项的新 PASS 记录到多指纹 LRU 桶：顶层保持最新一条以兼容旧读方，history 保留最近 N 条。"""
    hist: dict = {}
    if isinstance(old, dict):
        old_hist = old.get('history')
        if isinstance(old_hist, dict):
            for k, v in old_hist.items():
                if isinstance(v, dict) and v.get('result') == 'PASS':
                    hist[str(k)] = v
        ofp = old.get('fingerprint')
        if ofp and old.get('result') == 'PASS' and ofp not in hist:
            hist[str(ofp)] = {k: v for k, v in old.items() if k != 'history'}
    nfp = rec['fingerprint']
    flat = {k: v for k, v in rec.items() if k != 'history'}
    hist[nfp] = flat
    if len(hist) > CACHE_HISTORY_MAX:
        keep = sorted(hist.items(), key=lambda kv: str(kv[1].get('finished', '')), reverse=True)[:CACHE_HISTORY_MAX]
        hist = dict(keep)
    merged = dict(flat)
    if len(hist) > 1:
        merged['history'] = hist
    return merged


def file_stamps(root: Path, files) -> dict:
    """输入文件的 (修改时刻, 大小)。指纹是计划时的快照：同一个工作树里另一会话在项运行期间改代码时，这次的结论不作数
    （见 stamps_changed），不能写进缓存。"""
    out = {}
    for f in files:
        try:
            st = (root / f).stat()
            out[f] = (st.st_mtime_ns, st.st_size)
        except OSError:
            out[f] = None
    return out


def stamps_changed(root: Path, stamps: dict) -> list:
    """这些输入文件里在指纹算完之后被改过（或被删、被建）的那些。"""
    bad = []
    for f, sig in stamps.items():
        try:
            st = (root / f).stat()
            now = (st.st_mtime_ns, st.st_size)
        except OSError:
            now = None
        if now != sig:
            bad.append(f)
    return sorted(bad)


def cache_file(root: Path) -> Path:
    """缓存文件：在 root 所属的主工作树（heavy.shared_root）下，各工作树共用一份。"""
    return heavy.shared_root(root) / CACHE_FILE


def cache_lock(root: Path) -> heavy.Held:
    """读写缓存与 last-pass.json 时持有的文件锁（with cache_lock(root): …）。读也要取：Windows 上别的进程开着文件读时
    os.replace 替换不了它。CACHE_LOCK_SECONDS 秒内取不到时抛 heavy.Timeout。"""
    return heavy.exclusive(heavy.shared_root(root) / CACHE_LOCK, f'{root.name} gw test', timeout=CACHE_LOCK_SECONDS)


def _load_book(p: Path) -> dict:
    """读一份 {'entries': {…}} 的 JSON（缓存与 last-pass.json 同一格式）。文件不在时抛 FileNotFoundError，读不出时抛
    OSError 或 ValueError。"""
    book = _json_loads(p.read_bytes())
    entries = book.get('entries') if isinstance(book, dict) else None
    if not isinstance(entries, dict):
        raise ValueError('no entries')
    return {k: v for k, v in entries.items() if isinstance(v, dict)}


def _save_book(p: Path, entries: dict, schema: int) -> None:
    """整份原子替换（先写 <名>.tmp 再 os.replace）：读到的不会是一半。调用方持有 cache_lock。"""
    tmp = p.with_name(p.name + '.tmp')
    common.write_text(tmp, _json_dumps_book({'schema': schema, 'tool': 'host-ci', 'entries': entries}))
    os.replace(tmp, p)


def read_cache(root: Path) -> tuple:
    """缓存里的各条（项名 -> 条目）与读不出的原因。文件不在、读不出、格式不对、取不到锁时按没有缓存处理。"""
    p = cache_file(root)
    try:
        with cache_lock(root):
            return _load_book(p), ''
    except FileNotFoundError:
        return {}, ''
    except (OSError, ValueError, heavy.Timeout) as e:
        return {}, f'cache {common.rel(p, root)} could not be read ({e}); every item runs'


def write_cache(root: Path, entries: dict) -> str:
    """整份写出（持有 cache_lock）。两个 host-ci.py 同时写时依次进行；要在读到的条目上增改时用 cache_store。"""
    p = cache_file(root)
    try:
        with cache_lock(root):
            _save_book(p, entries, CACHE_SCHEMA)
    except (OSError, heavy.Timeout) as e:
        return f'cache {common.rel(p, root)} could not be written ({e}); the next run runs every item'
    return ''


def portable(cmd: list, root: Path | None = None) -> list:
    """命令行里本工具所在的树与被测工作树下的绝对路径换成仓库相对的写法（/ 分隔）。指纹的 command 部分由此与工作树的
    位置无关：同一份输入在别的工作树里得到同一条指纹，缓存跨工作树沿用。"""
    tops = [TOOLS.parent.resolve(), *([Path(root).resolve()] if root else [])]
    out = []
    for a in cmd:
        q = Path(a)
        if q.is_absolute():
            for t in tops:
                try:
                    a = q.relative_to(t).as_posix()
                    break
                except ValueError:
                    continue
        out.append(a)
    return out


def worktree_name(path: str) -> str:
    """缓存条目里记的工作树（绝对路径）的目录名，CACHED 一行与说明里写它；没记（旧条目）时为空串。"""
    return Path(path).name if path else ''


def cache_plan(root: Path, items: list, skip: set, fresh: bool) -> tuple:
    """这次可以沿用的项与各项的指纹：返回 ({序号: 沿用的条目}, {序号: 这次算出的指纹}, 说明)，序号与 run_items 的
    编号一致（从 1 起）。不缓存的情形见文件头"结果缓存"一节。"""
    if fresh or not items:
        return {}, {}, []
    index = repo_files(root, tuple(d for it in items for d in candidate_dirs(it)))
    wanted = {}
    for n, it in enumerate(items, 1):
        if it.kind in skip or it.skip_why or it.kind not in CACHE_KINDS or it.missing or it.unavailable:
            continue
        files = item_files(root, it, index)
        if files is None:
            continue
        wanted[n] = (it, files)
    if not wanted:
        return {}, {}, []
    versions = tool_versions(root)
    unknown = [v.split(' ', 1)[0] for v in versions if v.split(' ', 1)[-1].startswith(UNKNOWN_VERSION)]
    if unknown:
        return {}, {}, [f'nothing is cached: no version line for {" + ".join(unknown)} (a missing line would let a '
                        f'toolchain change go unnoticed; run gw test again when it can be read)']
    try:
        hashes = blob_hashes(root, set().union(*(f for _, f in wanted.values())))
    except common.GitError as e:
        return {}, {}, [f'nothing is cached: {e}']
    book, why = read_cache(root)
    keys = {}
    for n, (it, files) in wanted.items():
        fp = fingerprint(it, files, hashes, versions, root)
        fp['stamps'] = file_stamps(root, files)
        keys[n] = fp
    hits = {}
    home = str(heavy.shared_root(root))
    for n, fp in keys.items():
        entry = _cache_lookup(book.get(cache_key(items[n - 1])), fp['fingerprint'])
        if entry:
            # from 是那次运行的目录（相对它的工作树）；worktree 是那个工作树，没记它的条目来自缓存所在的主工作树
            hits[n] = {'from': entry.get('run_dir', ''), 'worktree': entry.get('worktree') or home,
                       'finished': entry.get('finished', ''), 'fingerprint': fp['fingerprint'], 'parts': fp['parts'],
                       'last_line': entry.get('last_line', '')}
    return hits, keys, ([why] if why else [])


def cache_store(root: Path, items: list, results: list, run_dir: Path, keys: dict) -> str:
    """把这次 PASS 的项写回缓存（沿用的、FAIL、SKIP 的不写；输入在运行期间被改过的不写），条目记运行目录与工作树。
    读、改、写在同一次 cache_lock 里：两个 host-ci.py 同时写回时各自的条目都留下。返回写出的说明（写不出时是原因）。"""
    if not keys:
        return ''
    now = datetime.now().astimezone().isoformat(timespec='seconds')
    new, stale = {}, []
    for n, it in enumerate(items, 1):
        rec = results[n - 1] if n - 1 < len(results) else None
        if n not in keys or not rec or rec.get('cached') or rec['status'] != 'PASS':
            continue
        bad = stamps_changed(root, keys[n].get('stamps') or {})
        if bad:
            stale.append(f'{it.name} ({", ".join(bad[:WHY_MAX])}{" …" if len(bad) > WHY_MAX else ""})')
            continue
        new[cache_key(it)] = {'result': 'PASS', 'fingerprint': keys[n]['fingerprint'], 'parts': keys[n]['parts'],
                              'run_dir': common.rel(run_dir, root), 'worktree': str(Path(root).resolve()),
                              'finished': now, 'last_line': rec.get('last_line', '')}
    why = ''
    if new:
        p = cache_file(root)
        try:
            with cache_lock(root):
                try:
                    book = _load_book(p)
                except (OSError, ValueError):  # 不在或读不出：从空的写起，读不出的原因已在 cache_plan 写过
                    book = {}
                for k, v in new.items():
                    book[k] = _cache_merge_entry(book.get(k), v)
                _save_book(p, book, CACHE_SCHEMA)
        except (OSError, heavy.Timeout) as e:
            why = f'cache {common.rel(p, root)} could not be written ({e}); the next run runs every item'
    if stale:
        why = '; '.join(x for x in (why, f'not cached: inputs changed while these items ran (another session is '
                                        f'editing this worktree): {"; ".join(stale[:WHY_MAX])}') if x)
    return why


def _cached_record(run_dir: Path, n: int, it: Item, hit: dict) -> dict:
    """沿用上一次 PASS 的那一项的记录：没有日志与用例用时，秒数记 0；cached 写来源运行目录、它的工作树与指纹的三个
    组成。"""
    wt = hit.get('worktree', '')
    rec = {'name': it.name, 'kind': it.kind, 'command': it.command(run_dir.as_posix(), it.case_file(f'{n:02d}')),
           'why': it.why, 'status': 'PASS', 'exit': 0, 'seconds': 0.0, 'alone': False, 'case_source': '',
           'case_count': 0, 'cases': [], 'last_line': hit.get('last_line', ''), 'log': '',
           'note': '; '.join(x for x in (it.note, f"cached: same inputs as the PASS in {hit['from']} "
                                                  f"({worktree_name(wt) or '?'})") if x),
           'fingerprint': hit['fingerprint'],
           'cached': {'from': hit['from'], 'worktree': wt, 'finished': hit.get('finished', ''),
                      'fingerprint': hit['fingerprint'], 'parts': hit['parts'],
                      'last_line': hit.get('last_line', '')}}
    return rec


# ---- 单项用时预算 ----------------------------------------------------------------------------------------------
# 每项上一次 PASS 的用时记在主工作树的 LAST_PASS_FILE（与缓存同一把锁、同一格式），各工作树共用：键同缓存（类|项名），
# 值是秒数、结束时刻、运行目录与工作树。沿用缓存的项不记（秒数为 0）。跑完的项（PASS 或 FAIL）比它上一次 PASS 慢
# BUDGET_RATIO 倍以上且超过 BUDGET_MIN_SECONDS 秒时记 budget，终端写 TEST-BUDGET 一行；判定不变。

def last_pass_file(root: Path) -> Path:
    return heavy.shared_root(root) / LAST_PASS_FILE


def read_last_pass(root: Path) -> dict:
    """各项上一次 PASS 的记录；读不出时为空字典（这一次不比，不改判定，不另写说明）。"""
    try:
        with cache_lock(root):
            return _load_book(last_pass_file(root))
    except (OSError, ValueError, heavy.Timeout):
        return {}


def over_budget(seconds: float, last: float) -> bool:
    return seconds > BUDGET_MIN_SECONDS and last > 0 and seconds >= BUDGET_RATIO * last


def mark_budget(items: list, results: list, last: dict) -> None:
    """跑过的项比上一次 PASS 慢得多时写 rec['budget'] = {'last_pass': 秒, 'from': 运行目录, 'worktree': 工作树}。"""
    for it, rec in zip(items, results):
        if rec.get('cached') or rec['exit'] is None:
            continue
        prev = last.get(cache_key(it)) or {}
        try:
            p = float(prev.get('seconds') or 0)
        except (TypeError, ValueError):
            continue
        if over_budget(rec['seconds'], p):
            rec['budget'] = {'last_pass': p, 'from': prev.get('run_dir', ''), 'worktree': prev.get('worktree', '')}


def budget_lines(results: list) -> list:
    return [f'TEST-BUDGET: {r["name"]} took {r["seconds"]:.0f} s (last pass {r["budget"]["last_pass"]:.0f} s)'
            for r in results if r.get('budget')]


def store_last_pass(root: Path, items: list, results: list, run_dir: Path) -> str:
    """把这次跑过且 PASS 的项的用时写进 LAST_PASS_FILE。返回写不出的原因（写出时为空串）。"""
    now = datetime.now().astimezone().isoformat(timespec='seconds')
    new = {cache_key(it): {'seconds': rec['seconds'], 'finished': now, 'run_dir': common.rel(run_dir, root),
                           'worktree': str(Path(root).resolve())}
           for it, rec in zip(items, results) if rec['status'] == 'PASS' and not rec.get('cached') and rec['seconds'] > 0}
    if not new:
        return ''
    p = last_pass_file(root)
    try:
        with cache_lock(root):
            try:
                book = _load_book(p)
            except (OSError, ValueError):
                book = {}
            book.update(new)
            _save_book(p, book, 1)
    except (OSError, heavy.Timeout) as e:
        return f'{common.rel(p, root)} could not be written ({e}); the next run has no time budget for these items'
    return ''


def lanes(items: list) -> tuple[list, list, list, list]:
    """(build 一类, 共用 test/out 的一条线, mesa 与 arch 的一条线, 其余可并发的项)，各为 [(序号, 项)]，序号从 1 起。"""
    numbered = list(enumerate(items, 1))
    first = [x for x in numbered if x[1].kind == 'build']
    host = [x for x in numbered if host_lane(x[1])]
    heavy = [x for x in numbered if x[1].kind in SERIAL_BUILD]
    taken = {n for n, _ in first + host + heavy}
    return first, host, heavy, [x for x in numbered if x[0] not in taken]


def _est_seconds(it: Item, last: dict | None) -> float:
    if not last:
        return 0.0
    prev = last.get(cache_key(it)) or {}
    try:
        return float(prev.get('seconds') or 0.0)
    except (TypeError, ValueError):
        return 0.0


def run_items(root: Path, run_dir: Path, items: list, skip: set, jobs: int = JOBS, cached: dict | None = None,
              say=None, last: dict | None = None) -> list:
    """运行选中的项，返回报告的各条（按选中的次序）。jobs 为 1 时依次运行；否则照 JOBS 一处的说明分路并发，
    并按 last-pass 耗时降序（LPT）投递 rest 池，并发时失败的项最后单独再跑一次。cached 是 cache_plan 给出的沿用项
    （序号 -> 条目）：这些项不运行，按上一次 PASS 的记录。say 打印等全机名额与目录锁时的等待行。"""
    pwsh = shutil.which('pwsh')
    recs: dict = {}
    errors: list = []
    hits = cached or {}

    def go(group: list, extra_env: dict | None = None) -> None:
        try:
            for n, it in group:
                if n in hits:
                    recs[n] = _cached_record(run_dir, n, it, hits[n])
                    continue
                renv = extra_env if (extra_env and it.kind == 'py') else None
                recs[n] = _run_one(root, run_dir, n, it, skip, pwsh, say=say,
                                   deadline=hang_deadline(it, last), runtime_env=renv)
        except BaseException as e:  # noqa: BLE001  线程里的异常交回主线程再抛，与依次运行时一样中断
            errors.append(e)

    if jobs <= 1:
        go(list(enumerate(items, 1)))
    else:
        first, host, heavy_lane, rest = lanes(items)
        if last and len(rest) > 1:
            # 最长用时优先（LPT）：让最重套件在 t=0 立即起步，短套件填满间隙，拉平 CPU 曲线。
            rest = sorted(rest, key=lambda pair: (-_est_seconds(pair[1], last), pair[0]))
        active_xdist = sum(
            1 for n, it in rest
            if n not in hits and it.kind == 'py' and it.kind not in skip and not it.skip_why
            and not it.unavailable and not it.missing and _is_xdist_py(root, item_test_file(it))
        )
        rest_py_env: dict[str, str] = {}
        if active_xdist >= 1 and not os.environ.get('GPUWIN_PYTEST_WORKERS', '').strip():
            # 按令牌池实际同时放行的重测上限（tokens // 4）封顶，避免 8 套排队时把在跑的 4 套压到 n=2 导致大核欠载。
            tok = heavy.token_count()
            tok_cap = max(1, tok // 4) if tok is not None else jobs
            rest_py_env['GPUWIN_PYTEST_ACTIVE'] = str(max(1, min(active_xdist, jobs, tok_cap)))
        go(first)
        if errors:
            raise errors[0]
        threads = [threading.Thread(target=go, args=(g,)) for g in (host, heavy_lane) if g]
        for t in threads:
            t.start()
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            for x in rest:
                pool.submit(go, [x], rest_py_env or None)
        for t in threads:
            t.join()
    if errors:
        raise errors[0]
    if jobs > 1:
        alone_py_env: dict[str, str] = {}
        if not os.environ.get('GPUWIN_PYTEST_WORKERS', '').strip():
            alone_py_env['GPUWIN_PYTEST_ACTIVE'] = '1'
        for n, it in enumerate(items, 1):
            first_rec = recs[n]
            # 没有启动过的（缺脚本、缺 pwsh）与依次跑的 build 一类不重跑：单独再跑结果相同
            # 挂住被结束的也不重跑：单独再跑只是再等一个上限（见 HANG_RATIO 一处）
            if (first_rec['status'] != 'FAIL' or first_rec['exit'] is None or it.kind == 'build'
                    or first_rec.get('hang')):
                continue
            again = _run_one(root, run_dir, n, it, skip, pwsh, suffix='-alone', say=say,
                             deadline=hang_deadline(it, last),
                             runtime_env=(alone_py_env or None) if it.kind == 'py' else None)
            again['parallel'] = {'status': first_rec['status'], 'exit': first_rec['exit'], 'log': first_rec['log'],
                                 'last_line': first_rec['last_line']}
            again['note'] = '; '.join(x for x in (again['note'],
                                                   f'failed when run alongside other items (exit {first_rec["exit"]}, '
                                                   f'log {first_rec["log"]}); run again alone: {again["status"]}') if x)
            recs[n] = again
    mark_alone(recs)
    return [recs[n] for n in range(1, len(items) + 1)]


def mark_alone(recs: dict) -> None:
    """报告每项的 alone：本次运行里同一时刻没有别的项在跑（--jobs 1、build 一类先跑、并发时失败后单独再跑的那一次）。
    SLOW 行只认这样的项：并发时的秒数含争用。"""
    spans = {n: r['_span'] for n, r in recs.items() if r.get('_span')}
    for n, r in recs.items():
        r.pop('_span', None)
        if n in spans:
            t0, t1 = spans[n]
            r['alone'] = not any(t0 < o1 and o0 < t1 for m, (o0, o1) in spans.items() if m != n)


def mesa_out_names(root: Path) -> set:
    try:
        return set(os.listdir(root / 'mesa' / 'out'))
    except OSError:
        return set()


def _built_from(out_dir: Path, build_dir: Path) -> bool:
    """mesa/out/ 下的一个产物目录由 build_dir 编出：某个架构子目录的 source.txt 写着 'builddir <该目录>'。"""
    for sub in out_dir.iterdir():
        try:
            text = (sub / 'source.txt').read_text(encoding='utf-8-sig')
        except OSError:
            continue
        for line in text.splitlines():
            if line.startswith('builddir') and _same(line[len('builddir'):].strip(), str(build_dir)):
                return True
    return False


def _tree_size(p: Path) -> int:
    return sum(f.stat().st_size for f in p.rglob('*') if f.is_file())


def take_mesa_out(root: Path, run_dir: Path, before: set, build_dir: Path) -> tuple[list, int, str]:
    """构建脚本在本项运行期间拷进 <工作树>/mesa/out/ 的产物目录（运行前没有、名字是 MESA_OUT_RE、source.txt 写的
    构建目录是本项的）移进运行目录的 mesa-out/：mesa/out/ 是 tools/build.ps1 不给实体参数时的缺省输入，本脚本编的
    产物不应混进去；运行目录随旧产物回收一并删除。同一秒的同名目录合并。返回 (移走的目录名, 字节数, 出错原因)。"""
    out = root / 'mesa' / 'out'
    moved, size = [], 0
    for name in sorted(mesa_out_names(root) - before):
        src = out / name
        if not (MESA_OUT_RE.match(name) and src.is_dir() and _built_from(src, build_dir)):
            continue
        dest = run_dir / 'mesa-out' / name
        try:
            n = _tree_size(src)
            dest.mkdir(parents=True, exist_ok=True)
            for child in src.iterdir():
                target = dest / child.name
                k = 2
                while target.exists():
                    target = dest / f'{child.name}-{k}'
                    k += 1
                shutil.move(str(child), str(target))
            src.rmdir()
        except OSError as e:
            return moved, size, f'arch: cannot move mesa/out/{name} into {common.rel(dest, root)} ({e}); it stays in mesa/out'
        moved.append(name)
        size += n
    return moved, size, ''


# ---- 报告 ------------------------------------------------------------------------------------------------------

def _test_source(root: Path) -> tuple[str, str, list]:
    """记录开测时的提交与工作区。不能把带着未提交代码跑的用例归给干净的 HEAD。"""
    if not (root / '.git').exists():
        return '', '', []
    try:
        raw = common.git(root, '--no-optional-locks', 'status', '--porcelain=v2', '--branch', '--no-renames', '-z',
                         '--no-ahead-behind', '--untracked-files=all', '--ignore-submodules=all')
    except common.GitError:
        return '', '', []
    head, branch, dirty = '', '', []
    for line in raw.split('\0'):
        if line.startswith('# branch.oid ') and not line.endswith('(initial)'):
            head = line.split()[2]
        elif line.startswith('# branch.head ') and not line.endswith('(detached)'):
            branch = line.split(' ', 2)[2]
        elif line.startswith(('1 ', 'u ', '? ')):
            dirty.append(line.split(' ', {'1': 8, 'u': 10, '?': 1}[line[0]])[-1])
    return branch, head, sorted(dirty)


def issue_of(branch: str) -> str:
    """分支 iss-<文档号小写>-t<序号> -> 问题单号；推不出时为空串。规则取 gwlib/schemas.py。"""
    if not branch:
        return ''
    try:
        from gwlib import schemas
        return schemas.work_of(branch)[0]
    except Exception:  # noqa: BLE001  schemas 不可用时报告的 issue 字段为空
        return ''


def write_report(root: Path, run_dir: Path, report: dict) -> list:
    text = json.dumps(report, ensure_ascii=False, indent=2) + '\n'
    paths = [run_dir / 'test-report.json', root / 'tmp' / 'ci-host' / 'test-report.json']
    for p in paths:
        tmp = p.with_suffix(f'.{os.getpid()}.tmp')
        common.write_text(tmp, text)
        os.replace(tmp, p)
    return paths


def _why(it) -> str:
    why = ', '.join(it.why)
    return f'{why} (+{it.hits - len(it.why)})' if it.hits > len(it.why) else why


def _arch_names(items, shown: int = 8) -> str:
    """arch 项（Item 或报告里的一项）的名字去掉 'arch ' 前缀，逗号相隔，超过 shown 个时另写余数。"""
    names = [(it.name if isinstance(it, Item) else it['name']).removeprefix('arch ') for it in items]
    more = f' (+{len(names) - shown})' if len(names) > shown else ''
    return ', '.join(names[:shown]) + more


def _names(items, shown: int = 8) -> str:
    """报告里几项的项名，逗号相隔，超过 shown 个时另写余数。"""
    names = [(it.name if isinstance(it, Item) else it['name']) for it in items]
    more = f' (+{len(names) - shown})' if len(names) > shown else ''
    return ', '.join(names[:shown]) + more


def _parser() -> argparse.ArgumentParser:
    ap = argparse.ArgumentParser(prog='gw test', usage='%(prog)s [--base REF | --paths PATH ...] [options]',
                                 description='Select and run the host builds and tests touched by the change set.')
    common.add_common_args(ap)
    ap.add_argument('--base', default='main', help='changes since merge-base BASE...HEAD (default main)')
    ap.add_argument('--paths', nargs='+', action='extend', default=[], metavar='PATH', help='use these paths as the change set')
    ap.add_argument('--paths-file', metavar='FILE', help='file listing changed paths, one per line')
    ap.add_argument('--asan', action='store_true', help='pass -Asan to host test scripts that declare it')
    ap.add_argument('--analyze', action=argparse.BooleanOptionalAction, default=True,
                    help='MSVC /analyze on driver .c (default on)')
    ap.add_argument('--analyze-baseline', action='store_true',
                    help='regenerate analyze-baseline.txt from driver/*.c')
    ap.add_argument('--fresh', action='store_true', help='run every selected item: ignore the cache')
    # 帮助按 80 列折行不超过 30 行（AGENTS.md 第 5 节），各项说明尽量一行写完
    ap.add_argument('--testmon', action='store_true', help='py tests via pytest-testmon (default in fast mode)')
    ap.add_argument('--fast', action='store_true', help='default: skip indirect slow tool suites; use testmon')
    ap.add_argument('--full', action='store_true', help='run all transitive tool/py suites without testmon')
    ap.add_argument('--list', action='store_true', help='only list the selected items and why; run nothing')
    ap.add_argument('--profile', action='store_true',
                    help='print the slowest cases of the previous report')
    ap.add_argument('--skip', action='append', default=[], metavar='KINDS', help=f'any of {",".join(KINDS)}')
    ap.add_argument('--skip-item', action='append', default=[], metavar='NAME',
                    help='item to leave out, named as --list shows (repeatable)')
    ap.add_argument('--jobs', type=int, default=JOBS, metavar='N', help=f'parallel items (1: serial; default {JOBS})')
    ap.add_argument('--mesa-src', metavar='DIR', help='mesa source tree for the meson tests')
    ap.add_argument('--mesa-build', metavar='DIR', help='x64 meson build directory (from mesa/build.ps1)')
    ap.add_argument('--tables', metavar='JSON', help='build.ps1 -TablesJson output (skips one pwsh run)')
    ap.add_argument('--legacy', action='store_true', help='for run-changed.ps1: host/tool selection as JSON')
    return ap


def skip_kinds(values: list) -> set:
    """--skip 的各个值（可重复给出，每个值逗号分隔）-> 类名集合。有 KINDS 以外的名字时抛 Usage。"""
    skip = {k.strip() for v in values for k in v.split(',') if k.strip()}
    if skip - set(KINDS):
        raise Usage(f'--skip takes {", ".join(KINDS)}; got {", ".join(sorted(skip - set(KINDS)))}')
    return skip


def legacy(root: Path, args) -> int:
    """--legacy：build、host、tool 三类的项与 doc-lint 的文件清单打印成一行 JSON。--skip 去掉这几类的项，check 在其中时
    lint_files 为空列表（doc-lint 一项即本脚本的 check 一类）；其余几类本来不在输出里，给了也不报错。不给 --skip 时
    输出不变。出错（含 --skip 写错类名）时只打印 error 一项，退出码 1：调用方 run-changed.ps1 读这一项写出原因。"""
    try:
        skip = skip_kinds(args.skip)
        if args.paths or args.paths_file:
            files = given_paths(args.paths, args.paths_file)
        else:
            files = changed_files(root, args.base)[1]
        plan, _ = shared_items(root, files, False)
    except (Usage, common.GitError, RuntimeError, OSError) as e:
        print(json.dumps({'error': str(e)}, ensure_ascii=False))
        return 1
    lint = [] if 'check' in skip else [f for f in files if lintable(f) and (root / f).is_file()]
    print(json.dumps({'changed': files, 'items': [{'name': it.name, 'argv': it.argv, 'why': it.why}
                                                   for it in plan.values() if it.kind not in skip],
                      'lint_files': lint}, ensure_ascii=False))
    return 0


def profile(root: Path, out) -> int:
    """--profile：只读上一份报告（tmp/ci-host/test-report.json）的逐用例用时，打印最慢的 PROFILE_TOP 条。"""
    p = root / 'tmp' / 'ci-host' / 'test-report.json'
    try:
        rep = json.loads(p.read_text(encoding='utf-8'))
    except (OSError, ValueError) as e:
        return out.finish(1, f'HOST-CI: PROFILE (cannot read {common.rel(p, root)}: {e}; run gw test first)')
    cases = [(c['seconds'], it['name'], c['name']) for it in rep.get('items', []) for c in it.get('cases') or []]
    cases.sort(key=lambda c: (-c[0], c[1], c[2]))
    out.add(f'profile: {common.rel(p, root)} from {rep.get("started", "")} ({rep.get("result", "")}, '
            f'{len(cases)} case(s) recorded, {len(rep.get("items") or [])} item(s)); slowest {PROFILE_TOP}:')
    for sec, item, name in cases[:PROFILE_TOP]:
        out.add(f'{sec:8.2f} s  {item}  {name}')
    return out.finish(0, f'HOST-CI: PROFILE ({min(len(cases), PROFILE_TOP)} of {len(cases)} case(s))')


def main(argv=None) -> int:
    argv = list(sys.argv[1:] if argv is None else argv)
    if argv and argv[0] == '--unittest-cases':
        if len(argv) < 2:
            print('usage: host-ci.py --unittest-cases <JSON> [unittest arguments...]')
            return 2
        return unittest_cases(argv[1], argv[2:])
    if argv and argv[0] == '--kernel-ltcg-msbuild':
        return run_kernel_ltcg(argv[1:])
    common.setup_stdio()
    ap = _parser()
    args = ap.parse_args(argv)
    root = common.repo_root(args.root)
    if args.legacy:
        return legacy(root, args)
    try:
        skip = skip_kinds(args.skip)
    except Usage as e:
        ap.error(str(e))
    if args.jobs < 1:
        ap.error(f'--jobs takes a whole number from 1 up; got {args.jobs}')
    started = datetime.now().astimezone()
    out = common.Output('test', root, json_mode=args.json, max_lines=MAX_LINES)
    if args.profile:
        return profile(root, out)
    if args.analyze_baseline:
        return generate_analyze_baseline(root, out)
    try:
        if args.paths or args.paths_file:
            scope, base, mb = 'paths', '', ''
            files = given_paths(args.paths, args.paths_file)
            head_line = f'host-ci: {len(files)} given path(s)'
        else:
            scope, base = 'base', args.base
            mb, files = changed_files(root, base)
            head_line = (f'host-ci: {len(files)} changed file(s) since {base} '
                         f'(merge base {mb[:12]}, with uncommitted and untracked files)')
        items, notes = select(root, files, args, base, scope, mb=mb)
        if scope == 'base':
            notes += tmp_copy_notes(root, depth_limit=1 if args.list else 2)
        full_mode = bool(getattr(args, 'full', False)) or os.environ.get('GPUWIN_FULL_TEST', '').strip() == '1'
        fast_mode = bool(getattr(args, 'fast', False)) or (not full_mode and not getattr(args, 'fresh', False))
        if fast_mode:
            # 缺省快速模式（最短路径即默认；--full 跑全量级联）：保留全部驱动/mesa/轻量检查与直接命中的慢测，
            # 仅跳过跨工具间接级联的重型 py/tool 套件，并为 py 开启 testmon（除非已显式关闭）。
            _direct_py = {
                'test_host_ci.py': ('tools/ci/host-ci.py', 'tools/merge-batch.py', 'tools/gw.py', 'test/run-changed.ps1'),
                'test_greenq.py': ('tools/gwlib/greenq.py', 'tools/greenq.py', 'tools/test/_queue_db.py',
                                   'tools/test/_queue_fakes.py'),
                'test_compose.py': ('tools/board/compose-batch.py',),
                'test_status.py': ('tools/status.py', 'tools/now-template.html', 'tools/gwlib/db.py',
                                   'tools/gwlib/ops.py', 'tools/gwlib/slots.py'),
                'test_db.py': ('tools/gwlib/db.py', 'tools/gwlib/ops.py', 'tools/gwlib/slots.py',
                               'tools/gwlib/schema.sql'),
                'test_work.py': ('tools/work.py', 'tools/wave.py', 'tools/quick.py', 'tools/gwlib/ops.py',
                                 'tools/gwlib/slots.py'),
                'test_flow.py': ('tools/work.py', 'tools/wave.py', 'tools/greenq.py', 'tools/gwlib/ops.py',
                                 'tools/test/_queue_fakes.py'),
                'test_build_batch.py': ('tools/pkg/', 'tools/build.ps1'),
                'test_doc_lint.py': ('tools/doc-lint.py',),
                'test_hooks.py': ('tools/commit-rules.py', 'tools/model-names.txt', 'tools/hooks/'),
                'test_gw_new.py': ('tools/new-doc.py', 'tools/gwlib/newdoc.py'),
                'test_heavy.py': ('tools/gwlib/heavy.py', 'tools/gwlib/cpu.py',
                                  'tools/lib/build-dir-lock.ps1', 'tools/lib/cpu-affinity.ps1',
                                  'tools/test/_slow_guard.py', SLOW_TABLE),
            }
            changed_low = {f.lower() for f in files}
            skipped_fast = 0
            for it in items:
                if it.kind == 'py' and isinstance(it.table, PyTest):
                    own = {f'tools/test/{it.table.file}'.lower(), *(p.lower() for p in _direct_py.get(it.table.file, (it.table.prefixes[0],)))}
                    direct = any(
                        (p.endswith('/') and any(c.startswith(p) for c in changed_low)) or (p in changed_low)
                        for p in own
                    )
                    if it.heavy and not direct:
                        it.skip_why = 'skipped by default fast mode (pass --full for indirect py suites)'
                        skipped_fast += 1
                    elif '-k' not in it.argv and os.environ.get('GPUWIN_TESTMON', '').strip() != '0':
                        it.env['GPUWIN_TESTMON'] = '1'
                elif it.kind == 'tool' and it.heavy and isinstance(it.table, ToolTest):
                    own = {it.table.script.lower(), it.table.prefixes[0].lower()}
                    if it.name in ('test-board-exec', 'test-board-run'):
                        own.update(it.table.prefixes)
                    # 拆出去的用例文件与样本（tools/test/cases/、samples/uninstall/）算入口脚本本身的直接改动
                    own.update(p.lower() for p in it.table.prefixes
                               if p.lower().startswith(('tools/test/cases/', 'tools/test/samples/uninstall/')))
                    direct = any(
                        (p.endswith('/') and any(c.startswith(p) for c in changed_low)) or (p in changed_low)
                        for p in own
                    )
                    if not direct:
                        it.skip_why = 'skipped by default fast mode (pass --full for indirect slow tool suites)'
                        skipped_fast += 1
            if skipped_fast:
                notes.append(f'fast mode (default): skipped {skipped_fast} indirect heavy tool/py suite(s); pass --full to run all')
        if getattr(args, 'testmon', False):
            for it in items:
                if it.kind == 'py':
                    it.env['GPUWIN_TESTMON'] = '1'
                    it.env['GPUWIN_TESTMON_COLD'] = '1'
        if scope == 'base':
            try:
                root_untracked = [p for p in _lines(root, 'ls-files', '--others', '--exclude-standard') if '/' not in p]
                if root_untracked:
                    shown_u = ', '.join(root_untracked[:5]) + (f' (+{len(root_untracked) - 5})' if len(root_untracked) > 5 else '')
                    notes.append(f'WARNING: {len(root_untracked)} untracked file(s) in repo root may widen selection: {shown_u}')
            except common.GitError:
                pass
        skip_items(items, args.skip_item)
    except Usage as e:
        return out.finish(2, f'host-ci: {e}')
    except (common.GitError, RuntimeError, OSError) as e:
        return out.finish(1, f'host-ci: {e}')

    if args.list:
        out.add(head_line)
        # 本机不具备的 arch 项（缺构建目录等）合成一行，各项的原因进日志：一次改共享头可选出十几个构建
        idle = [it for it in items if it.kind == 'arch' and it.kind not in skip and it.unavailable]
        for it in items:
            if it.kind in skip:
                state = '  SKIP (--skip)'
            elif it.skip_why:
                state = f'  SKIP ({it.skip_why.removeprefix("skipped by ")})'
            elif it.missing:
                state = f'  MISSING: {it.missing}'
            elif it.unavailable:
                state = f'  SKIP: {it.unavailable}'
                # 只有 arch 项并进合成的一行；mesa 一项的 SKIP 照常写在终端
                if len(idle) > 1 and it.kind == 'arch':
                    out.detail(f'  {it.kind:<7} {it.name}  <- {_why(it)}{state}')
                    continue
            else:
                state = ''
            line = f'  {it.kind:<7} {it.name}  <- {_why(it)}{state}'
            if len(line) > SHOWN_MAX:
                # 与运行时一样：终端截断，整行全文进日志
                out.add(line[:SHOWN_MAX - 3] + '...')
                out.detail(line)
                continue
            out.add(line)
        if len(idle) > 1:
            out.add(f'  arch    SKIP {len(idle)} build(s) not available here: {_arch_names(idle)}')
        for s in notes:
            out.add('NOTE ' + s)
        out.data(changed_files=files, base=base, base_commit=mb, notes=notes,
                 items=[{'name': it.name, 'kind': it.kind, 'command': it.command('{run}', it.case_file()), 'why': it.why,
                         'note': it.note, 'missing': it.missing, 'unavailable': it.unavailable,
                         'skipped': it.kind in skip or bool(it.skip_why), 'heavy': it.heavy, 'lock_dir': it.lock_dir}
                        for it in items])
        return out.finish(0, f'HOST-CI: LIST ({len(items)} item(s); nothing was run)')

    run_dir = new_run_dir(root)
    branch, head, dirty_paths = _test_source(root)
    mesa_src = None
    if any(it.kind == 'mesa' and not (it.unavailable or it.skip_why) for it in items):
        mesa_src = Path(args.mesa_src).resolve() if args.mesa_src else mesa_dirs(root)[0]
        mesa_start = _test_source(mesa_src)
    out.log_path = run_dir / 'host-ci.log'
    hits, keys, more = cache_plan(root, items, skip, args.fresh)
    notes += more
    said = threading.Lock()

    def say(line: str) -> None:
        # 等全机名额与目录锁的行立即打印（其余各行在结束时一并打印）：--json 时打到标准错误，标准输出只留那一个对象
        with said:
            print(line, file=sys.stderr if args.json else sys.stdout, flush=True)

    cpu.apply('all')
    results = run_items(root, run_dir, items, skip, args.jobs, hits, say=say, last=read_last_pass(root))
    for n, fp in keys.items():
        # 算出的指纹写进报告：可以缓存的项都有，沿用的那次也写（cached.fingerprint 与它相同）
        if n - 1 < len(results):
            results[n - 1]['fingerprint'] = fp['fingerprint']
    for r in results:
        notes += r.pop('_notes', [])
    why = cache_store(root, items, results, run_dir, keys)
    if why:
        notes.append(why)
    mark_budget(items, results, read_last_pass(root))
    why = store_last_pass(root, items, results, run_dir)
    if why:
        notes.append(why)
    waited = [r for r in results if r.get('heavy_wait', 0) >= 1]
    if waited:
        notes.append('waited for a heavy slot or a build directory before running: '
                     + ', '.join(f'{r["name"]} {r["heavy_wait"]:.0f} s' for r in waited))
    moved = [r['mesa_out'] for r in results if r.get('mesa_out')]
    if moved:
        notes.append(f'arch: moved {sum(len(m["moved"]) for m in moved)} artifact dir(s) '
                     f'({sum(m["bytes"] for m in moved) / 1048576:.0f} MB) from mesa/out/ to {moved[0]["to"]}/; '
                     f'gw gc reclaims them with the run')
    finished = datetime.now().astimezone()
    counts = {k: sum(1 for r in results if r['status'] == k.upper()) for k in ('pass', 'fail', 'skip')}
    counts['cached'] = sum(1 for r in results if r.get('cached'))
    counts['over_budget'] = sum(1 for r in results if r.get('budget'))
    after_branch, after_head, after_dirty = _test_source(root)
    mesa_head = ''
    if mesa_src and any(it['kind'] == 'mesa' and it['status'] in ('PASS', 'FAIL') for it in results):
        mesa_end = _test_source(mesa_src)
        if mesa_start == mesa_end and not mesa_start[2]:
            mesa_head = mesa_start[1]
        else:
            notes.append('Mesa checkout changed or not clean; cannot attest to a Mesa commit')
    if (branch, head) != (after_branch, after_head):
        notes.append('branch or HEAD changed during validation; report cannot attest to a commit')
        head = ''
    report = {
        'schema': 1, 'tool': 'host-ci', 'result': 'FAIL' if counts['fail'] else 'PASS' if counts['pass'] else 'NOT_RUN',
        'started': started.isoformat(timespec='seconds'), 'finished': finished.isoformat(timespec='seconds'),
        'seconds': round((finished - started).total_seconds(), 1), 'root': str(root), 'branch': branch,
        'head': head, 'mesa_head': mesa_head, 'issue': issue_of(branch), 'scope': scope, 'base': base, 'base_commit': mb,
        'dirty_paths': sorted(set(dirty_paths) | set(after_dirty)),
        'options': {'asan': args.asan, 'analyze': args.analyze, 'fresh': args.fresh, 'skip': sorted(skip),
                    'skip_items': list(args.skip_item), 'jobs': args.jobs},
        'changed_files': files, 'items': results, 'counts': counts, 'notes': notes,
        'run_dir': common.rel(run_dir, root),
    }
    paths = write_report(root, run_dir, report)
    out.add(f'{head_line}; logs {common.rel(run_dir, root)}/')
    # 合成一行的只是本机不具备、归属不符等的 arch 项；本工作树的目录正被别的进程使用而没有运行的各自一行，看得出要重跑
    idle = [r for r in results
            if r['kind'] == 'arch' and r['status'] == 'SKIP' and f'not run: {BUSY_HEAD}' not in r['note']]
    # 沿用上次结果的项：多项时合成一行，各自一行进日志（终端 25 行的上限留给失败与说明）
    reused = [r for r in results if r.get('cached')]
    for r in results:
        if r.get('cached'):
            line = (f'CACHED {r["name"]} (from {worktree_name(r["cached"]["worktree"]) or "?"} {r["cached"]["from"]}, '
                    f'fingerprint {r["cached"]["fingerprint"][:12]})')
            (out.detail if len(reused) > 1 else out.add)(line)
            continue
        if r['status'] == 'SKIP':
            # 原因可能自带 '; '（归属不符的几处），从 'not run: ' 处取；过长的截断，全文在报告
            why = r['note'].split('not run: ', 1)[1] if 'not run: ' in r['note'] else r['note'].rsplit('; ', 1)[-1]
            why = why if len(why) <= SHOWN_MAX else why[:SHOWN_MAX - 3] + '...'
            line = f'SKIP {r["name"]} ({why})'
            if len(idle) > 1 and r in idle:
                out.detail(line)
                continue
            out.add(line)
            continue
        if 'diagnostics' in r and r['status'] == 'FAIL':
            # --analyze 不通过：结论之后逐条列出去重的诊断，超出 ANALYZE_SHOWN 的进日志
            judged = r['note'].rsplit('; ', 1)[-1].split(', first: ', 1)[0]
            out.add(f'FAIL {r["name"]} ({r["seconds"]:.0f} s): {judged[:200]}')
            for n, d in enumerate(r['diagnostics']):
                (out.add if n < ANALYZE_SHOWN else out.detail)(f'  {d}')
            continue
        tail = f': {r["last_line"]}' if r['status'] == 'FAIL' else ''
        if r['status'] == 'PASS' and r.get('known_diagnostics'):
            # 只剩已知告警表放过的告警：计数写在这一行
            tail = ': ' + r['note'].rsplit('; ', 1)[-1]
        # 并发时失败、单独再跑过的：结果取单独那一次，括号里写出并发时的退出码
        again = f'; alone, exit {r["parallel"]["exit"]} alongside others' if r.get('parallel') else ''
        out.add(f'{r["status"]:<4} {r["name"]} ({r["seconds"]:.0f} s{again}){tail}')
    if len(idle) > 1:
        out.add(f'SKIP {len(idle)} arch build(s) not run: {_arch_names(idle)} (reasons in the report)')
    if len(reused) > 1:
        out.add(f'CACHED {len(reused)} item(s) with the same inputs as their last PASS run: '
                f'{_names(reused)} (source run directories and fingerprints in the report)')
    # 单独运行而超过 SLOW_SECONDS 的项：排在末行之前，按秒数降序（并发时的秒数含争用，不算）
    for s in slow_lines(results):
        out.add(s)
    # 比上一次 PASS 慢得多的项：判定不变，末行括注计数
    for s in budget_lines(results):
        out.add(s)
    for s in notes:
        out.add('NOTE ' + s)
    out.add('report: ' + ', '.join(common.rel(p, root) for p in paths[:1] + paths[2:]))
    out.data(**report)
    n = len(results)
    over = f', {counts["over_budget"]} over budget' if counts['over_budget'] else ''
    if counts['fail']:
        return out.finish(1, f'HOST-CI: FAIL ({counts["fail"]} of {n}{over})')
    if not counts['pass']:
        return out.finish(0, f'HOST-CI: NOT_RUN ({n} selected; no executed or cached PASS)')
    cached_n = f', {counts["cached"]} cached' if counts['cached'] else ''
    return out.finish(0, f'HOST-CI: PASS ({n} item(s){cached_n}{over})')


if __name__ == '__main__':
    sys.exit(main())
