# ComputiOS SDK & Syscall Reference

## 1. Filesystem & Path Conventions

ComputiOS uses explicit volume prefixes (`<drive>:/path/to/file`) across both `libc` (`fopen`, `open`, `stat`, `remove`) and raw `cpos::sys::*` calls:

| Volume | Filesystem | Typical Contents |
| --- | --- | --- |
| `1:/` | **CPFS** (Root OS Disk) | `1:/cpos/system/` (kernel, fonts, drivers, session), `1:/apps/ComputiOS/`, `1:/users/<username>/` |
| `2:/` | **FAT32** (Secondary Disk) | User files, sideloaded `.elf` apps/games, game assets/saves (`build/fat32.vhd` in QEMU) |

* Retrieve the logged-in user's home directory (`1:/users/<name>`) via `cpos::gui::get_user_home(buf, sizeof(buf))`.
* Standard output (`stdout`, FD `1`) and standard error (`stderr`, FD `2`) stream directly to the serial debug console (`COM1` / QEMU `-serial stdio`).

---

## 2. Standard C & C++ Library (`libc.a`)

All standard C headers have matching C++ `<c*>` wrappers (`<cstdio>`, `<cstdlib>`, `<cstring>`, `<cmath>`, `<cctype>`, `<ctime>`, `<cstdint>`, `<cstddef>`, `<cstdarg>`, `<cerrno>`, `<cassert>`, `<climits>`).

| Header | Provided Functions & Types |
| --- | --- |
| `<stdlib.h>` | `malloc`, `calloc`, `realloc`, `free`, `strdup`, `strndup`, `atoi`, `atol`, `atoll`, `atof`, `strtol`, `strtoul`, `strtoll`, `strtoull`, `strtod`, `strtof`, `abs`, `labs`, `llabs`, `div`, `ldiv`, `rand`, `srand`, `qsort`, `bsearch`, `atexit`, `exit`, `_Exit`, `abort`, `getenv` |
| `<stdio.h>` | `FILE*` (`stdin`, `stdout`, `stderr`), `fopen`, `fdopen`, `fclose`, `fflush`, `fread`, `fwrite`, `fseek`, `ftell`, `rewind`, `feof`, `ferror`, `clearerr`, `fileno`, `fgetc`, `getc`, `getchar`, `ungetc`, `fgets`, `fputc`, `putc`, `putchar`, `fputs`, `puts`, `remove`, `perror`, `printf`, `fprintf`, `sprintf`, `snprintf`, `vprintf`, `vfprintf`, `vsprintf`, `vsnprintf`, `sscanf`, `vsscanf` |
| `<string.h>` / `<strings.h>` | `memcpy`, `memmove`, `memset`, `memcmp`, `memchr`, `strlen`, `strnlen`, `strcpy`, `strncpy`, `strcat`, `strncat`, `strcmp`, `strncmp`, `strcasecmp`, `strncasecmp`, `strchr`, `strrchr`, `strstr`, `strspn`, `strcspn`, `strpbrk`, `strtok`, `strtok_r`, `strerror` |
| `<math.h>` | `fabs[f]`, `floor[f]`, `ceil[f]`, `trunc[f]`, `round[f]`, `sqrt[f]`, `exp[f]`, `log[f]`, `log10[f]`, `pow[f]`, `sin[f]`, `cos[f]`, `tan[f]`, `asin[f]`, `acos[f]`, `atan[f]`, `atan2[f]`, `fmod[f]`, `isnan`, `isinf`, `isfinite`, `M_PI`, `INFINITY`, `NAN` |
| `<ctype.h>` | `isalnum`, `isalpha`, `isblank`, `iscntrl`, `isdigit`, `isgraph`, `islower`, `isprint`, `ispunct`, `isspace`, `isupper`, `isxdigit`, `tolower`, `toupper` |
| `<time.h>` | `clock` (`CLOCKS_PER_SEC = 1000`, 1 ms resolution), `time` (UTC epoch seconds from RTC), `difftime`, `mktime`, `gmtime`, `localtime` |
| `<unistd.h>` / `<fcntl.h>` / `<sys/stat.h>` | `open` (`O_RDONLY`, `O_WRONLY`, `O_RDWR`, `O_CREAT`, `O_TRUNC`, `O_APPEND`), `read`, `write`, `close`, `lseek`, `unlink`, `rmdir`, `stat`, `mkdir`, `isatty`, `getpid`, `sleep`, `usleep` |
| `<errno.h>` / `<assert.h>` / `<inttypes.h>` | `errno`, POSIX `E*` error constants, `assert()`, `PRI*` fixed-width format specifiers |

---

## 3. Native Syscall Reference (`cpos::sys`)

Include `<cpos/syscall.hpp>` for direct kernel interfaces.

### Process & Memory
* `cpos::sys::spawn(const char* path)` -> child `pid` or `< 0`
* `cpos::sys::wait(int64_t pid, int64_t* out_status = nullptr)` -> waited `pid`
* `cpos::sys::getpid()` -> current `pid`
* `cpos::sys::yield()` -> yields CPU time slice
* `cpos::sys::exit(int64_t status)` -> terminates process immediately (bypasses `libc` `atexit` handlers; prefer `exit()` from `<stdlib.h>` in C/C++ apps)
* `cpos::sys::mmap(uint64_t size, uint32_t prot)` / `munmap(void* addr, uint64_t size)` -> page-aligned virtual memory allocation
* `cpos::sys::shm_create(uint64_t size)` -> `shm_id` / `shm_map(int64_t shm_id)` -> cross-process shared memory pointer

### VFS & System Info
* `open(path, OPEN_READ | OPEN_WRITE | OPEN_CREATE | OPEN_TRUNC)`, `read(fd, buf, len)`, `write(fd, buf, len)`, `lseek(fd, offset, whence)`, `close(fd)`
* `stat(path, FileInfo* out)`, `statfs(path, FsStats* out)`, `readdir(path, DirEntry* out, max_entries)`, `mkdir(path)`, `unlink(path)`
* `uptime_ms()` -> monotonic milliseconds since boot (1 ms resolution)
* `get_time(RtcTime* out)` / `set_time(const RtcTime* t)` -> hardware UTC clock
* `sysinfo(SysInfo* out)` -> total system RAM

### IPC, Services & Object Manager (`obmgr`)
* `ipc_send(uint32_t dst_pid, const IpcMessage* msg)` / `ipc_recv(IpcMessage* out, bool blocking)`
* `service_register(const char* name)` / `service_find(const char* name)` -> named userspace daemon discovery
* `ob_open(path, rights)`, `ob_close(handle)`, `ob_read(...)`, `ob_write(...)`, `ob_ioctl(...)`, `ob_list(...)`, `ob_stat(...)` -> hierarchical kernel Object Manager handles (`\Devices`, `\Ports`, `\Sections`, `\Processes`)

### Userspace Driver Model (UDM) Hardware Calls
* `pci_find(class_sub, vendor_dev, idx)`, `pci_cfg_read(...)`, `pci_cfg_write(...)`
* `port_in(port, width)`, `port_out(port, width, val)`
* `map_mmio(phys, size)`, `alloc_dma_page(uint64_t* out_phys)`
* `irq_register(irq)`, `irq_ack(irq)`, `irq_unregister(irq)`
