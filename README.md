# Freedom OS

A small x86 (32-bit) teaching kernel written from scratch in C and assembly.
Boots via Multiboot (GRUB or QEMU `-kernel`), brings up IRQs, paging, a
cooperative task scheduler, a RAM file system with optional disk persistence,
and ring 3 (user-mode) processes with a small syscall ABI.

## Features

- Multiboot-compliant boot (`boot.s`) — runs under GRUB or `qemu -kernel`
- Interrupts: PIC remap, IRQ0 timer, IRQ1 keyboard (`isr.s`, `kernel.c`)
- Memory: physical page allocator (`pmm.c`), heap allocator (`heap.c`), paging (`paging.c`)
- Cooperative scheduler with kernel tasks and user (ring 3) processes (`sched.c`)
- In-RAM file system with directories, files, copy/remove (`fs.c`, `fs.h`)
- ATA/IDE disk driver (`ata.c`) with a simple on-disk persistence format (`persist.c`) — the file system can be saved to and loaded from a real/virtual disk
- Ring 3 user programs with a syscall interface over `int 0x80` (`user/`)
- A built-in interactive shell (type commands at the prompt after boot)

## Requirements

Build and run on Linux (or WSL) with:

- `gcc` and `as`/`ld`/`objcopy` with 32-bit support (`gcc-multilib` / `libc6-dev-i386` on Debian/Ubuntu)
- `qemu-system-i386` to run the kernel
- `grub-mkrescue` + `xorriso` (only needed for the `iso`/`run-iso` targets)

## Building and running

```sh
make            # builds freedom.bin (kernel) and all user/*.bin programs
make run        # boots freedom.bin directly in QEMU with a 16 MB virtual disk (disk.img)
make iso        # builds a bootable freedom.iso via GRUB
make run-iso    # boots freedom.iso in QEMU
make test       # builds and runs the host-side unit tests (tests/*.c) with ASan/UBSan
make clean      # removes all build artifacts
```

`make run` creates `disk.img` (16 MB, zero-filled) on first run and attaches
it as an IDE drive. The file system stays purely in RAM until you `format`
and `sync` it to disk (see below) — nothing is written to `disk.img` unless
you do that explicitly.

## Using the shell

After boot you get a prompt. Type `help` for a summary, or `help fs` /
`help mem` / `help prog` for the topics below. Commands are case-sensitive
and take the rest of the line as their argument.

### General

| Command | Description |
|---|---|
| `help [fs\|mem\|prog]` | show command help (overall or by topic) |
| `clear` | clear the screen |
| `echo <text>` | print text |
| `color <0-F>` | change the text color (hex nibble) |
| `uptime` | seconds and ticks since boot |
| `about` | OS name/version banner |
| `reboot` | sync the file system to disk and reboot (8042 reset) |
| `halt` | sync the file system to disk and halt the CPU |
| `crash` | deliberately trigger a CPU exception (divide-by-zero), to show the kernel survives it |

### Processes and tasks

| Command | Description |
|---|---|
| `ps` | list kernel tasks and user processes with state/CPU time |
| `spawn <counter\|spinner\|busy\|countdown>` | start a built-in kernel demo task |
| `kill <id>` | stop a task/process by id (the shell itself, id 0, can't be killed) |
| `run <prog> [args] [&]` | run a user-mode (ring 3) program from `/bin`; append `&` to run in the background |
| `<prog> [args]` | shorthand — same as `run`, just type the program name directly |
| Ctrl+C | stop the current foreground program |

### Memory

| Command | Description |
|---|---|
| `mem` | memory statistics (heap + physical pages) |
| `alloc <bytes>` | `kmalloc` a block, keeps it in one of 16 tracked slots |
| `free <slot>` | free a block allocated with `alloc` |
| `list` | list currently allocated `alloc` slots |
| `memtest` | self-test of the heap and page allocator |
| `vmtest` | self-test of virtual memory / paging |
| `peek <hex>` | read a 32-bit value at a memory address (e.g. `peek 0` to trigger a page fault) |

### File system (RAM, optionally persisted to disk)

| Command | Description |
|---|---|
| `ls [path]` | list a directory |
| `cd [path]` | change the current directory |
| `pwd` | print the current directory |
| `mkdir <path>` | create a directory |
| `touch <path>` | create an empty file |
| `cat <file>` | print a file's contents |
| `echo <text> > <file>` | write text to a file (`>>` appends instead of overwriting) |
| `cp <src> <dst>` | copy a file |
| `rm <path>` | remove a file or empty directory |
| `tree` | print the whole file system tree |
| `df` | file system usage statistics |
| `disk` | disk/storage status (model, size, whether it's formatted) |
| `sync` | save the in-RAM file system to disk immediately (also happens automatically) |
| `format yes` | initialize the attached disk as a Freedom OS volume (**erases it**) |

## User-mode programs (`/bin`, ring 3)

Run any of these with `run <name> [args]` or just `<name> [args]` at the
shell. Add `&` to run in the background; `Ctrl+C` stops a foreground one.

| Program | Description |
|---|---|
| `hello` | prints a greeting |
| `cat <file>` | reads and prints a file via the `open`/`read` syscalls |
| `ls [dir]` | lists a directory via the `list` syscall |
| `notes <file>` | appends typed lines to a file; an empty line saves and exits |
| `guess` | a number-guessing game using keyboard input |
| `count` | counts using `sleep`, as a scheduler demo |
| `spin` | a busy-loop demo |
| `evil`, `priv`, `badptr` | deliberately misbehaving programs (illegal instruction, privileged instruction, bad pointer) used to demonstrate that the kernel isolates and survives ring 3 faults |

Sources are in `user/*.c`; each is linked separately against `user/user.ld`
and loaded as a flat binary at a fixed user-mode address.

## Syscall ABI (`user/ulib.h`)

User programs talk to the kernel through `int 0x80` (syscall number in
`EAX`, up to three arguments in `EBX`/`ECX`/`EDX`, return value in `EAX`):

| # | Name | Signature |
|---|---|---|
| 1 | `SYS_WRITE` | `write(buf, len)` |
| 2 | `SYS_EXIT` | `exit(code)` |
| 3 | `SYS_SLEEP` | `sleep(ticks)` |
| 4 | `SYS_GETPID` | `getpid()` |
| 5 | `SYS_YIELD` | `yield()` |
| 6 | `SYS_TICKS` | `ticks()` — timer ticks since boot |
| 7 | `SYS_GETC` | `getc()` — blocking keyboard read |
| 8 | `SYS_OPEN` | `open(path, mode)` — mode: 0 read, 1 write (truncate), 2 append |
| 9 | `SYS_READ` | `read(fd, buf, n)` |
| 10 | `SYS_FWRITE` | `fwrite(fd, buf, n)` |
| 11 | `SYS_CLOSE` | `close(fd)` |
| 12 | `SYS_LIST` | `list(dir, index, struct udirent *)` — directory enumeration |

## Project layout

```
boot.s, isr.s, progs.s   assembly: boot entry, interrupt stubs, embedded user binaries
kernel.c                 shell, drivers glue, command dispatch
sched.c / sched.h        task scheduler, process management, syscalls
fs.c / fs.h              in-RAM file system
ata.c / ata.h            IDE/ATA disk driver
persist.c / persist.h    on-disk persistence format for the file system
pmm.c, heap.c, paging.c  physical memory, heap, and virtual memory
mem.h                    shared memory/paging declarations
linker.ld                kernel linker script
user/                    ring-3 user programs + user-mode linker script (user.ld) + ulib.h
tests/                   host-side unit tests (run with `make test`)
iso/                     GRUB config for building a bootable ISO
```
