/* regpeekversion.h: version of rk3588regpeek.sys, written by tools\build-regpeek.ps1 for every package.
   The comments in this file are intentionally in English: rk3588regpeek.rc includes this header and
   .rc files stay ASCII.
   This header is the single place the version lives: build-regpeek.ps1 writes it and stamps the same
   four numbers into the DriverVer line of the package INF. The .rc version resource takes the four
   numbers and REGPEEK_VER_STRING from here. Sources compiled without the script use the default
   in regpeek/regpeek_ioctl.h. */
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#ifndef REGPEEK_VERSION_H
#define REGPEEK_VERSION_H

#define REGPEEK_VER_A    1
#define REGPEEK_VER_B    0
#define REGPEEK_VER_C    0
#define REGPEEK_VER_D    0
#define REGPEEK_VER_STRING  "1.0.0.0"
#define REGPEEK_DRIVER_VERSION 0x01000000u

#endif /* REGPEEK_VERSION_H */
