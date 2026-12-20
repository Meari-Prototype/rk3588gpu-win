// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <dirent.h> 同名的替身头：mpp_common.c 只包含它，不遍历目录。
 * 声明按 Linux 的用法给出，替身的 opendir 返回失败。 */

struct dirent {
    char d_name[260];
};

typedef struct mppwin_dir DIR;

DIR *opendir(const char *name);
struct dirent *readdir(DIR *dir);
int closedir(DIR *dir);
