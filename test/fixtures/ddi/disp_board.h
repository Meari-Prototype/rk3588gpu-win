// disp_board.h：显示翻页用例（test/kshim/test_kmd_disp.c）用的开发板实测参数。每项注明出处文件与其中的字段，取值
//   原样抄录；只收测试用到的项。
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：TST-HOST-DISP
#pragma once

// 提交模式：docs/display/scanout/flip/platform.md，"开发板实测值"表的"提交模式"一行（1920×1080、行距 7680、格式 21）
#define BOARD_FLIP_WIDTH        1920u
#define BOARD_FLIP_HEIGHT       1080u
#define BOARD_FLIP_PITCH        7680u
#define BOARD_FLIP_FORMAT       21u          // D3DDDIFMT_A8R8G8B8

// 第一个口接管时读到的固件帧缓冲（ESMART2 的 MST，RKG_DISP.FwScanPa）：docs/display/scanout/flip/testing.md 的 "flip per port" 组
// （固件帧缓冲 0xe76e0000）。窗口长度取 1080p 一整面：docs/d3d-umd/present/primary-mode/platform.md 的"退役前板上实测"
// 一行（主表面大小 0x7e9000，与 1920×1080、pitch 7680 对得上）
#define BOARD_FW_SCAN_PA        0xE76E0000ull
#define BOARD_FW_SCAN_LEN       0x7E9000ull

// 光圈里的桌面地址：docs/display/scanout/flip/testing.md 的 "desk enable after tdr" 组，复位之后第一笔翻页写整张
// 线性表的地址 0x40000000（光圈基址），与复位前第二个口 CLUSTER1 扫描的 0x40818000
#define BOARD_FLIP_AP_ADDR      0x40000000ull
#define BOARD_FLIP_AP_ADDR_PREV 0x40818000ull

// 拒绝路径的注入：docs/display/scanout/flip/platform.md 的"开发板实测值"之后一段，FlipRejectOnce = 1 时这一笔
// 一个寄存器都不写（no register written），gpudiag disp 的 reject 计 1
#define BOARD_FLIP_REJECT_ONCE  1u

// 叠加平面的池：docs/display/mpo/layer-pool/platform.md 的"两个口的槽与归属"，Windows 会话读到的状态 A
// （OVL_LAYER_SEL 0x76543210、OVL_PORT_SEL 0xa5a47738：第一个口 VP2 占槽 4～7，CLUSTER3 是两张布局的层 1）
#define BOARD_OVL_LAYER_SEL     0x76543210u
#define BOARD_OVL_PORT_SEL      0xA5A47738u
// 电源状态：docs/display/mpo/plane-flip/testing.md 的 "yuv flip" 一行（SYS_STATUS0 取开发板实测的 0x00001002）
#define BOARD_SYS_STATUS0       0x00001002u
// 多平面叠加开关：docs/display/mpo/plane-flip/testing.md 中 "layers" 一组的输入（Mpo = 1）
#define BOARD_MPO               1u

// 两个平面：docs/display/mpo/plane-flip/testing.md 中 "layers" 一组的输入（第一个口单屏时系统交来的两个平面）。平面 1 层 1、
// 格式 21、源 0,0,960,540、目标 480,270,1440,810、行距 3840、Blend 0x0；平面 0 层 0、源与目标 0,0,1920,1080、
// 旋转 1、ColorSpaceType 0、Blend 0x1。板上的段地址是退役前的物理地址，这里换成光圈里已映射的那一块。
#define BOARD_OVL_SRC_W         960u
#define BOARD_OVL_SRC_H         540u
#define BOARD_OVL_PITCH         3840u
#define BOARD_OVL_DST_LEFT      480
#define BOARD_OVL_DST_TOP       270
#define BOARD_OVL_DST_RIGHT     1440
#define BOARD_OVL_DST_BOTTOM    810
#define BOARD_OVL_BLEND         0x0u
#define BOARD_DESK_BLEND        0x1u
// 编号：docs/display/mpo/plane-flip/testing.md 的 "desk off" 一行（d3d11probe -dflip：层 0 关、present id 984，层 1 在
// CLUSTER3 开着、present id 19970）；关层那一笔的编号取 docs/display/mpo/plane-flip/troubleshooting.md 第一行
// （开发板实测的关层编号 20013）
#define BOARD_MPO_DESK_OFF_ID   984ull
#define BOARD_MPO_OVL_ON_ID     19970ull
#define BOARD_MPO_OVL_OFF_ID    20013ull
