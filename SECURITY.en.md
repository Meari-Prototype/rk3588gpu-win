# Security Policy

[中文](SECURITY.md)

## Maintainer

rk3588gpu-win is maintained by Meari (@Meari-Prototype), who is also its
security contact.

## Reporting a vulnerability

Report privately through GitHub:
https://github.com/Meari-Prototype/rk3588gpu-win/security/advisories/new

Please do not open a public issue for security problems.

## Scope

- This repository's own code (`driver/`, `common/`, `idd/`, `umdfwd/`, `mft/`,
  `hdmirx/`, `hdmirxaud/`, `usbc/`, `regpeek/`, `acpi/`, `tools/`).
- Project-specific changes in the Mesa fork repository (`rk3588gpu-mesa`,
  https://github.com/Meari-Prototype/rk3588gpu-mesa).
- Upstream Mesa code, Arm Mali CSF firmware (`firmware/mali_csffw.bin`), and
  Windows itself are out of scope; please report vulnerabilities in those
  components to their respective upstreams (Mesa, Arm, Microsoft).

## Supported versions

Only the latest published release is supported.
