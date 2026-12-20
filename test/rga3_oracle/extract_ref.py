# extract_ref.py：RGA3/IEP2 对照台的参照抽取器。运行时从本机 ext-src 里的 Linux 厂商内核、MPP 用户态与 librga 源码
#   按名字取出宏、枚举、结构、数组与函数，原样写成几份 C 头文件，供 test/rga3_oracle/ 下的包装源文件编译。
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Meari
# 文档：TST-HOST-KMD
#
# 为什么在运行时抽取：参照是厂商内核源码，不复制其代码（GPL），只按名字抽取；
#   产物只写进 test\out\，仓库里只留抽取清单（本文件）。参照目录可由参数指定。
# 约束：
#   - 只读 ext-src，不改动参照文件；产物内容不变时不重写文件（主机自测按头文件的修改时刻判断是否重编）。
#   - 缺文件或缺条目时逐条写出 "MISSING <种类> <名字> in <文件>"，退出码 2；参数缺少或写错时 argparse 写出用法，
#     退出码同为 2；其余未预料的异常（例如读写产物失败）由 Python 打印回溯，退出码 1。
#   - 每个条目前写 #line，编译诊断指回参照文件的原始行号。
# 用法：python -I extract_ref.py --ext-src <ext-src 目录> --out <产物目录>
import argparse
import hashlib
import os
import re
import sys

KDRV = 'rockchip-kernel-6.1-mpp/drivers'
RGA = KDRV + '/video/rockchip/rga3'
MPPK = KDRV + '/video/rockchip/mpp'

# 参照文件：键 → 相对 ext-src 的路径
SOURCES = {
    'rga_h': RGA + '/include/rga.h',
    'rga_hw_config_h': RGA + '/include/rga_hw_config.h',
    'rga3_reg_info_h': RGA + '/include/rga3_reg_info.h',
    'rga3_reg_info_c': RGA + '/rga3_reg_info.c',
    'rga_common_c': RGA + '/rga_common.c',
    'rga_hw_config_c': RGA + '/rga_hw_config.c',
    'iep2_regs_h': MPPK + '/rockchip_iep2_regs.h',
    'mpp_iep2_c': MPPK + '/mpp_iep2.c',
    'rk_iommu_c': KDRV + '/iommu/rockchip-iommu.c',
    'mpp_user_iep2_c': 'rockchip-mpp/mpp/vproc/iep2/iep2.c',
    'mpp_user_iep2_api_h': 'rockchip-mpp/mpp/vproc/inc/iep2_api.h',
    'librga_api_cpp': 'librga-src/core/NormalRgaApi.cpp',
}

# MPP 用户态 iep2_init 里取初值的参数名（ctx->params.<名> = <整数>;）
MPP_DEFAULTS = (
    'md_theta', 'md_r', 'md_lambda', 'dect_resi_thr', 'osd_area_num', 'osd_gradh_thr', 'osd_gradv_thr',
    'osd_pos_limit_en', 'osd_pos_limit_num', 'osd_pec_thr', 'osd_line_num', 'me_pena', 'mv_similar_thr',
    'mv_similar_num_thr0', 'mv_bonus', 'me_thr_offset', 'mv_left_limit', 'mv_right_limit', 'eedi_thr0',
    'comb_t_thr', 'comb_feature_thr', 'comb_cnt_thr', 'ble_backtoma_num', 'mtn_en', 'roi_en', 'roi_layer_num',
)

# 对照台按这几行的换算写每帧参数（rga3_oracle 的 ref_iep2.c）；参照改了写法时在这里报缺，不静默沿用旧公式
MPP_REQUIRED_TEXT = (
    'memset(ctx->params.comb_osd_vld, 1, sizeof(ctx->params.comb_osd_vld));',
    'memcpy(ctx->params.mtn_tab, iep2_mtn_tab, sizeof(ctx->params.mtn_tab));',
    'ctx->params.src_y_stride = param->com.hor_stride;',
    'ctx->params.dst_y_stride = param->com.hor_stride;',
    'ctx->params.tile_cols = (param->com.width + 15) / 16;',
    'ctx->params.tile_rows = (param->com.height + 3) / 4;',
    'ctx->params.osd_pec_thr = (param->com.width * 26) >> 7;',
    'ctx->params.dil_mode = param->mode.dil_mode;',
    'ctx->params.dil_out_mode = param->mode.out_mode;',
    'ctx->params.dil_field_order = param->mode.dil_order;',
    'addr->y = img->mem_addr;',
    'addr->cbcr = img->uv_addr;',
    'addr->cr = img->v_addr;',
)


class Missing(Exception):
    pass


class Src:
    """一份参照文件：全文、按行起点的偏移表与逐字符的"是否在注释或字面量里"的掩码。"""

    def __init__(self, root, key):
        self.key = key
        self.rel = SOURCES[key]
        self.path = os.path.normpath(os.path.join(root, self.rel))
        if not os.path.isfile(self.path):
            raise Missing(f'MISSING FILE {self.rel} (looked at {self.path})')
        with open(self.path, 'rb') as f:
            raw = f.read()
        self.sha = hashlib.sha256(raw).hexdigest()
        self.size = len(raw)
        self.text = raw.decode('utf-8', errors='replace').replace('\r\n', '\n')
        self.code = self._mask(self.text)
        self.line_at = [0]
        for i, c in enumerate(self.text):
            if c == '\n':
                self.line_at.append(i + 1)

    @staticmethod
    def _mask(t):
        """把注释、字符串与字符字面量换成空格（换行保留），匹配括号时不被其中的符号干扰。"""
        out = list(t)
        i, n = 0, len(t)
        while i < n:
            c = t[i]
            if t.startswith('//', i):
                j = t.find('\n', i)
                j = n if j < 0 else j
                for k in range(i, j):
                    out[k] = ' '
                i = j
            elif t.startswith('/*', i):
                j = t.find('*/', i + 2)
                j = n if j < 0 else j + 2
                for k in range(i, j):
                    if out[k] != '\n':
                        out[k] = ' '
                i = j
            elif c in '"\'':
                j = i + 1
                while j < n and t[j] != c:
                    j += 2 if t[j] == '\\' else 1
                for k in range(i + 1, min(j, n)):
                    out[k] = ' '
                i = j + 1
            else:
                i += 1
        return ''.join(out)

    def line_of(self, pos):
        lo, hi = 0, len(self.line_at) - 1
        while lo < hi:
            mid = (lo + hi + 1) // 2
            if self.line_at[mid] <= pos:
                lo = mid
            else:
                hi = mid - 1
        return lo + 1

    def close_brace(self, open_pos):
        depth = 0
        for i in range(open_pos, len(self.code)):
            c = self.code[i]
            if c == '{':
                depth += 1
            elif c == '}':
                depth -= 1
                if depth == 0:
                    return i
        raise Missing(f'MISSING CLOSE-BRACE at line {self.line_of(open_pos)} in {self.rel}')

    def missing(self, kind, name):
        return Missing(f'MISSING {kind} {name} in {self.rel}')

    # ---- 条目 ----
    def macro(self, name):
        m = re.search(r'(?m)^[ \t]*#[ \t]*define[ \t]+' + re.escape(name) + r'\b', self.code)
        if not m:
            raise self.missing('MACRO', name)
        start = self.line_at[self.line_of(m.start()) - 1]
        end = start
        while True:
            nl = self.text.find('\n', end)
            nl = len(self.text) if nl < 0 else nl
            if not self.text[end:nl].rstrip().endswith('\\'):
                end = nl
                break
            end = nl + 1
        return start, end

    def block(self, kind, tag):
        """enum/struct 定义（含末尾的分号）。"""
        m = re.search(r'(?m)^' + kind + r'[ \t]+' + re.escape(tag) + r'\s*\{', self.code)
        if not m:
            raise self.missing(kind.upper(), tag)
        close = self.close_brace(self.code.index('{', m.start()))
        semi = self.code.index(';', close)
        return m.start(), semi + 1

    def array(self, name):
        m = re.search(r'(?m)^(?:static[ \t]+)?(?:const[ \t]+)?[A-Za-z_][\w \t]*?\b' + re.escape(name) +
                      r'\s*\[[^\]]*\]\s*=\s*\{', self.code)
        if not m:
            raise self.missing('ARRAY', name)
        close = self.close_brace(self.code.index('{', m.start()))
        semi = self.code.index(';', close)
        return m.start(), semi + 1

    def function(self, name):
        """函数定义：行首起的返回类型与名字，之后在括号深度 0 处先遇到 { 的才是定义（跳过原型）。"""
        for m in re.finditer(r'(?m)^[A-Za-z_][^;{}()\n]*?\b' + re.escape(name) + r'\s*\(', self.code):
            depth, i = 0, m.end() - 1
            while i < len(self.code):
                c = self.code[i]
                if c == '(':
                    depth += 1
                elif c == ')':
                    depth -= 1
                elif depth == 0 and c in '{;':
                    break
                i += 1
            if i < len(self.code) and self.code[i] == '{':
                return m.start(), self.close_brace(i) + 1
        raise self.missing('FUNCTION', name)

    def body_of(self, name):
        s, e = self.function(name)
        return self.text[s:e]

    def whole_header(self):
        """整份头文件：去掉 #include 行与单行的 extern 声明（它们指向本对照台不编译的内核对象）。"""
        keep = []
        for ln in self.text.split('\n'):
            if re.match(r'^\s*#\s*include\b', ln) or re.match(r'^\s*extern\b.*;\s*$', ln):
                keep.append('')
            else:
                keep.append(ln)
        return '#line 1 "%s"\n%s\n' % (self.path.replace('\\', '/'), '\n'.join(keep))

    def emit(self, span, rename=None):
        s, e = span
        body = self.text[s:e]
        if rename:
            body = re.sub(r'\b' + re.escape(rename[0]) + r'\b', rename[1], body, count=1)
        return '#line %d "%s"\n%s\n' % (self.line_of(s), self.path.replace('\\', '/'), body)


def items_in_order(src, specs):
    """按参照文件里的先后次序输出条目：参照文件里先定义后使用，次序不变就不必另写前置声明。"""
    spans = []
    for kind, name in specs:
        if kind == 'macro':
            sp = src.macro(name)
        elif kind in ('enum', 'struct'):
            sp = src.block(kind, name)
        elif kind == 'array':
            sp = src.array(name)
        elif kind == 'function':
            sp = src.function(name)
        else:
            raise ValueError(kind)
        spans.append(sp)
    spans.sort()
    return ''.join(src.emit(sp) for sp in spans)


def banner(what, srcs):
    lines = ['/* 由 test/rga3_oracle/extract_ref.py 在运行时生成，不入库，不要手改。', ' * 内容：' + what]
    for s in srcs:
        lines.append(' * 来源：ext-src/%s（%d 字节，sha256 %s）' % (s.rel, s.size, s.sha[:16]))
    lines.append(' */')
    return '\n'.join(lines) + '\n#pragma once\n'


def gen_rga3(S):
    h_rga, h_cfg, h_reg = S['rga_h'], S['rga_hw_config_h'], S['rga3_reg_info_h']
    c_reg, c_com, c_cfg = S['rga3_reg_info_c'], S['rga_common_c'], S['rga_hw_config_c']
    # rga3_data 的两项：命令段的寄存器数与地址转换方式（rga3_set_reg 按 mmu 选从模式）
    m = re.search(r'(?m)^const[ \t]+struct[ \t]+rga_hw_data[ \t]+rga3_data\s*=\s*\{', c_cfg.code)
    if not m:
        raise c_cfg.missing('OBJECT', 'rga3_data')
    body = c_cfg.code[m.start():c_cfg.close_brace(c_cfg.code.index('{', m.start()))]
    size = re.search(r'\.cmd_reg_size\s*=\s*(\d+)', body)
    mmu = re.search(r'\.mmu\s*=\s*(\w+)', body)
    if not size:
        raise c_cfg.missing('FIELD', 'rga3_data.cmd_reg_size')
    if not mmu:
        raise c_cfg.missing('FIELD', 'rga3_data.mmu')
    # 命令段的偏移宏：名字与取值都由编译器按头文件求值
    offs = sorted(set(re.findall(r'(?m)^[ \t]*#[ \t]*define[ \t]+(RGA3_\w+_OFFSET)\b', h_reg.code)))
    if not offs:
        raise h_reg.missing('MACRO', 'RGA3_*_OFFSET')
    types = [banner('RGA3 的类型、宏与 rga3_data 的两项', [h_rga, h_cfg, h_reg, c_reg, c_cfg]),
             h_rga.whole_header(), h_cfg.whole_header(), h_reg.whole_header(),
             c_reg.emit(c_reg.macro('FACTOR_MAX')),
             '#line %d "%s"\n' % (c_cfg.line_of(m.start()), c_cfg.path.replace('\\', '/')),
             '#define REF_RGA3_DATA_CMD_REG_SIZE %s\n#define REF_RGA3_DATA_MMU %s\n' % (size.group(1), mmu.group(1)),
             '#line 1 "extract_ref.py"\n',
             'static const struct { const char *Name; unsigned Off; } ref_rga3_cmd_offsets[] = {\n',
             ''.join('  { "%s", %s },\n' % (o, o) for o in offs), '};\n']
    funcs = [banner('rga_common.c 的格式判定与地址派生、rga3_reg_info.c 的命令生成与从模式写序', [c_com, c_reg]),
             items_in_order(c_com, [('function', n) for n in (
                 'rga_is_rgb_format', 'rga_is_yuv_format', 'rga_is_alpha_format', 'rga_is_yuv420_semi_planar_format',
                 'rga_is_yuv8bit_format', 'rga_is_yuv10bit_format', 'rga_is_yuv422p_format', 'rga_convert_addr',
                 'rga_swap_pd_mode')]),
             items_in_order(c_reg, [('function', n) for n in (
                 'RGA3_set_reg_win0_info', 'RGA3_set_reg_win1_info', 'RGA3_set_reg_wr_info',
                 'RGA3_set_reg_overlap_info', 'rga3_gen_reg_info', 'addr_copy', 'set_win_info', 'set_wr_info',
                 'rga_cmd_to_rga3_cmd', 'rga3_set_reg')])]
    lib = S['librga_api_cpp']
    tables = [banner('librga 的旋转角正弦、余弦表（16.16 定点）', [lib]),
              lib.emit(lib.array('sina_table'), ('sina_table', 'librga_sina_table')),
              lib.emit(lib.array('cosa_table'), ('cosa_table', 'librga_cosa_table'))]
    return {'rga3_types.h': ''.join(types), 'rga3_funcs.h': ''.join(funcs), 'librga_tables.h': ''.join(tables)}


def gen_iep2(S):
    h_regs, c_iep = S['iep2_regs_h'], S['mpp_iep2_c']
    types = [banner('IEP2 的寄存器宏与 mpp_iep2.c 的参数类型', [h_regs, c_iep]), h_regs.whole_header(),
             items_in_order(c_iep, [('macro', 'TILE_WIDTH'), ('macro', 'TILE_HEIGHT'), ('macro', 'MVL'),
                                    ('macro', 'MVR'), ('macro', 'to_iep_task'), ('macro', 'to_iep2_dev'),
                                    ('enum', 'rockchip_iep2_fmt'), ('enum', 'rockchip_iep2_yuv_swap'),
                                    ('enum', 'rockchip_iep2_dil_ff_order'), ('enum', 'rockchip_iep2_dil_mode'),
                                    ('enum', 'ROCKCHIP_IEP2_PD_COMP_FLAG'), ('array', 'iep2_mtn_tab'),
                                    ('struct', 'iep2_addr'), ('struct', 'iep2_params')])]
    funcs = [banner('mpp_iep2.c 的五个配置函数与 iep2_run', [c_iep]),
             items_in_order(c_iep, [('array', 'iep2_tru_list_vld_tab'), ('function', 'iep2_config'),
                                    ('function', 'iep2_osd_cfg'), ('function', 'iep2_mtn_tab_cfg'),
                                    ('function', 'iep2_tru_list_cfg'), ('function', 'iep2_comb_cfg'),
                                    ('function', 'iep2_run')])]
    u_c, u_h = S['mpp_user_iep2_c'], S['mpp_user_iep2_api_h']
    init = u_c.body_of('iep2_init')
    defs = []
    for name in MPP_DEFAULTS:
        vals = re.findall(r'ctx->params\.' + name + r'\s*=\s*(\d+)\s*;', init)
        if not vals:
            raise u_c.missing('DEFAULT', 'iep2_init: ctx->params.' + name)
        # 取最后一次赋值：md_lambda 先在 RK3528 分支里赋 4 或 8，最后一次是其余芯片（含 RK3588）的 else 分支
        defs.append('#define MPP_IEP2_DEF_%s %s\n' % (name, vals[-1]))
    for t in MPP_REQUIRED_TEXT:
        if t not in u_c.text:
            raise u_c.missing('TEXT', repr(t))
    user = [banner('MPP 用户态 IEP2 的枚举、缺省运动表与 iep2_init 的参数初值', [u_c, u_h]),
            items_in_order(u_h, [('enum', 'IEP2_FIELD_ORDER'), ('enum', 'IEP2_FMT'), ('enum', 'IEP2_YUV_SWAP'),
                                 ('enum', 'IEP2_DIL_MODE'), ('enum', 'IEP2_OUT_MODE')]),
            u_c.emit(u_c.array('iep2_mtn_tab'), ('iep2_mtn_tab', 'mpp_user_iep2_mtn_tab')),
            '#line %d "%s"\n' % (u_c.line_of(u_c.function('iep2_init')[0]), u_c.path.replace('\\', '/')),
            ''.join(defs)]
    return {'iep2_types.h': ''.join(types), 'iep2_funcs.h': ''.join(funcs), 'mpp_iep2_user.h': ''.join(user)}


def gen_iommu(S):
    c = S['rk_iommu_c']
    macros = ('RK_MMU_DTE_ADDR', 'RK_MMU_STATUS', 'RK_MMU_COMMAND', 'RK_MMU_PAGE_FAULT_ADDR', 'RK_MMU_ZAP_ONE_LINE',
              'RK_MMU_INT_RAWSTAT', 'RK_MMU_INT_CLEAR', 'RK_MMU_INT_MASK', 'RK_MMU_INT_STATUS', 'RK_MMU_AUTO_GATING',
              'RK_MMU_CMD_ENABLE_PAGING', 'RK_MMU_CMD_DISABLE_PAGING', 'RK_MMU_CMD_ENABLE_STALL',
              'RK_MMU_CMD_DISABLE_STALL', 'RK_MMU_CMD_ZAP_CACHE', 'RK_MMU_CMD_PAGE_FAULT_DONE',
              'RK_MMU_CMD_FORCE_RESET', 'RK_MMU_IRQ_PAGE_FAULT', 'RK_MMU_IRQ_BUS_ERROR', 'DTE_ADDR_DUMMY',
              'RK_DTE_PT_ADDRESS_MASK', 'RK_DTE_PT_VALID', 'RK_DTE_PT_ADDRESS_MASK_V2', 'DTE_HI_MASK1', 'DTE_HI_MASK2',
              'DTE_HI_SHIFT1', 'DTE_HI_SHIFT2', 'PAGE_DESC_HI_MASK1', 'PAGE_DESC_HI_MASK2',
              'RK_PTE_PAGE_ADDRESS_MASK', 'RK_PTE_PAGE_FLAGS_MASK', 'RK_PTE_PAGE_WRITABLE', 'RK_PTE_PAGE_READABLE',
              'RK_PTE_PAGE_VALID', 'RK_PTE_PAGE_REPRESENT', 'RK_IOVA_DTE_MASK', 'RK_IOVA_DTE_SHIFT', 'RK_IOVA_PTE_MASK',
              'RK_IOVA_PTE_SHIFT')
    funcs = ('rk_dte_pt_address_v2', 'rk_mk_dte_v2', 'rk_mk_pte_v2', 'rk_iova_dte_index', 'rk_iova_pte_index')
    out = [banner('rockchip-iommu.c 第 2 版表项的编码、反解与 IOVA 的两级下标', [c]),
           items_in_order(c, [('macro', n) for n in macros] + [('function', n) for n in funcs])]
    return {'iommu_ref.h': ''.join(out)}


def write_if_changed(path, text):
    data = text.encode('utf-8')
    if os.path.isfile(path):
        with open(path, 'rb') as f:
            if f.read() == data:
                return False
    tmp = path + '.tmp'
    with open(tmp, 'wb') as f:
        f.write(data)
    os.replace(tmp, path)
    return True


def main():
    ap = argparse.ArgumentParser(description='extract RGA3/IEP2/IOMMU reference items from ext-src')
    ap.add_argument('--ext-src', required=True)
    ap.add_argument('--out', required=True)
    a = ap.parse_args()
    root = os.path.abspath(a.ext_src)
    if not os.path.isdir(root):
        print(f'MISSING DIR ext-src {root}')
        return 2
    miss = []
    srcs = {}
    for key in SOURCES:
        try:
            srcs[key] = Src(root, key)
        except Missing as e:
            miss.append(str(e))
    if miss:
        for m in miss:
            print(m)
        return 2
    files = {}
    for gen in (gen_rga3, gen_iep2, gen_iommu):
        try:
            files.update(gen(srcs))
        except Missing as e:
            miss.append(str(e))
    if miss:
        for m in miss:
            print(m)
        return 2
    os.makedirs(a.out, exist_ok=True)
    changed = [n for n, t in sorted(files.items()) if write_if_changed(os.path.join(a.out, n), t)]
    manifest = ''.join('%s %d %s\n' % (s.rel, s.size, s.sha) for s in srcs.values())
    write_if_changed(os.path.join(a.out, 'manifest.txt'), manifest)
    print('extract: ok (%d files from %d sources, %d rewritten) -> %s' % (len(files), len(srcs), len(changed), a.out))
    return 0


if __name__ == '__main__':
    try:
        sys.exit(main())
    except Missing as e:
        print(e)
        sys.exit(2)
