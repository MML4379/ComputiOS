# Contributing to ComputiOS

Contributions, bug reports, and ideas are welcome.

## Before Submitting a Pull Request
1. Make sure the project builds cleanly with `./build.ps1`.
2. Boot and test your changes in QEMU (`./build.ps1 -Run`) and check COM1 serial output for exceptions or warnings.
3. Keep pull requests focused on a single feature or fix.
4. For larger architectural changes (filesystems, drivers, syscall ABI, etc.), open an issue first to discuss the design.

## Reporting Bugs
Use the bug report template and include the COM1 serial log whenever possible—especially any exception vector, error code, and `rip` address.
