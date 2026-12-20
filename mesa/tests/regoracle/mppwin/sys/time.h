// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <sys/time.h> 同名的替身头：时间值与 gettimeofday 的声明。
 * kmpp.h 有一个按值含着 struct timeval 的结构，所以这里要给出定义。
 * Windows 的 winsock2.h 也定义同名结构；同时包含两者的翻译单元会冲突，
 * 本程序把含 winsock2.h 的向量头与含 MPP 头的文件分在不同的翻译单元。 */

#include <time.h>

#ifndef MPPWIN_TIMEVAL_DEFINED
#define MPPWIN_TIMEVAL_DEFINED
struct timeval {
    long tv_sec;
    long tv_usec;
};
#endif

int gettimeofday(struct timeval *tv, void *timezone);
