// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
// 文档：VID-TEST-ORCL
#pragma once
/* 与 Linux 的 <semaphore.h> 同名的替身头：MPP 用到的信号量接口。
 * sem_t 除了全零初始化以外，其它用法都需要 sem_init；实现见 mppwin.c。 */

#include <time.h>

typedef struct {
    void *impl;     /* 内部的 Windows 信号量，sem_init 时建立 */
} sem_t;

int sem_init(sem_t *sem, int pshared, unsigned int value);
int sem_destroy(sem_t *sem);
int sem_wait(sem_t *sem);
int sem_trywait(sem_t *sem);
int sem_timedwait(sem_t *sem, const struct timespec *abstime);
int sem_post(sem_t *sem);
int sem_getvalue(sem_t *sem, int *value);
