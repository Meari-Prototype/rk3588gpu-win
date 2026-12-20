/* usbcversion.h: version of rk3588usbc.sys, written by tools\build-usbc.ps1 for every package.
   The comments in this file are intentionally in English: rk3588usbc.rc includes this header and
   .rc files stay ASCII.
   This header is the single place the version lives: build-usbc.ps1 writes it, stamps the same four
   numbers into the DriverVer line of the package INF, and the driver reports them (the "init:" log
   line and USBC_STATE.DriverVersion). The .rc version resource takes the four numbers and
   USBC_VER_STRING from here. Sources compiled without the script (the host unit test
   test/hosttest_usbc.c) use the default in usbc/usbc_ioctl.h instead. */
// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Meari
#ifndef USBC_VERSION_H
#define USBC_VERSION_H

#define USBC_VER_A    1
#define USBC_VER_B    0
#define USBC_VER_C    0
#define USBC_VER_D    0
#define USBC_VER_STRING  "1.0.0.0"
#define USBC_DRIVER_VERSION 0x01000000u

#endif /* USBC_VERSION_H */
