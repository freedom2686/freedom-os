# Freedom OS

A small x86 (32-bit) teaching kernel written from scratch in C and assembly.
Boots via Multiboot (GRUB or QEMU `-kernel`), brings up IRQs, paging, a
preemptive task scheduler, a RAM file system with optional disk persistence,
ring 3 (user-mode) processes with a small syscall ABI, a graphical desktop,
a TCP/IP network stack and a simple web browser.

## Features

- Multiboot-compliant boot (`boot.s`) — runs under GRUB or `qemu -kernel`
- Interrupts: PIC remap, IRQ0 timer, IRQ1 keyboard (`isr.s`, `kernel.c`)
- Memory: physical page allocator (`pmm.c`), heap allocator (`heap.c`), paging (`paging.c`)
- Preemptive scheduler with kernel tasks and user (ring 3) processes (`sched.c`)
- In-RAM file system with directories, files, copy/remove (`fs.c`, `fs.h`)
- ATA/IDE disk driver (`ata.c`) with a simple on-disk persistence format (`persist.c`) — the file system can be saved to and loaded from a real/virtual disk
- Ring 3 user programs with a syscall interface over `int 0x80` (`user/`)
- A built-in interactive shell (type commands at the prompt after boot)
- Graphical desktop (`gui`) with windows, mouse, files, notes and Ukrainian input
- Ethernet (Intel e1000/e1000e, Realtek RTL8139) with ARP, IPv4, ICMP, UDP, DHCP, DNS and a TCP client
- Prototype text web browser (HTTP only) in the desktop, and `web` / `get` in the shell
- Prototype Wi-Fi client (802.11 + WPA2-PSK), currently only with a **simulated** radio — see below

## Requirements

Build and run on Linux (or WSL) with:

- `gcc` and `as`/`ld`/`objcopy` with 32-bit support (`gcc-multilib` / `libc6-dev-i386` on Debian/Ubuntu)
- `qemu-system-i386` to run the kernel
- `grub-mkrescue` + `xorriso` (only needed for the `iso`/`run-iso` targets)

## Building and running

```sh
make            # builds freedom.bin (kernel) and all user/*.bin programs
make run        # boots freedom.bin directly in QEMU with a 16 MB virtual disk (disk.img) and a network card
make run NIC=rtl8139   # same with another card: e1000 (default), e1000e, rtl8139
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
| `help [fs\|mem\|prog\|net]` | show command help (overall or by topic) |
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
| `rm [-r] <path>` | remove a file or folder (`-r`: folder together with its contents) |
| `tree` | print the whole file system tree |
| `df` | file system usage statistics |
| `disk` | disk/storage status (model, size, whether it's formatted) |
| `sync` | save the in-RAM file system to disk immediately (also happens automatically) |
| `format yes` | initialize the attached disk as a Freedom OS volume (**erases it**) |

### Network

| Command | Description |
|---|---|
| `net` | show network cards, addresses, link state |
| `net dhcp` | ask for an address again (DHCP also runs automatically) |
| `net static <ip> <mask> <gateway> <dns>` | set the address by hand |
| `ping <host>` | check whether a host answers |
| `dns <host>` | look up the IP address of a name |
| `web <url>` | print a web page as text |
| `get <url> <file>` | download a file (up to 64 KB) |
| `wifi` | Wi-Fi state |
| `wifi scan`, `wifi connect <name> [password]`, `wifi disconnect` | use a wireless network |
| `wifi sim [off]` | turn the simulated radio and access points on or off |
| `lspci` | list PCI devices (vendor:device IDs) |

Ctrl+C cancels a running network command.

## Browser

Start the desktop (`gui`), open the menu and choose **Браузер**. Type an address
or search words and press Enter. Arrows, PageUp/PageDown, Home/End, Space, the
mouse wheel and the scrollbar scroll; F5 reloads; Backspace goes back.

It is a prototype and shows text only: headings, lists, links, preformatted
text, UTF-8 and windows-1251. Not supported yet:

- **HTTPS.** Only `http://` pages open directly. For an `https://` page the
  browser offers a text version through [FrogFind](http://frogfind.com), a
  third-party service that sees the address and the page. Search also uses it.
- Images, CSS, JavaScript, forms, cookies and `#anchors`
- Pages over 1 MB (the beginning is shown)

Everything travels unencrypted, so don't open anything private with it.

## Wi-Fi: what works and what doesn't

There is **no driver for any real Wi-Fi card yet**, so the system cannot join a
real wireless network. `lspci` and `wifi` report a card if one is present.

What exists is the hardware-independent part (`wifi.c`, `crypto.c`): scanning,
authentication, association, the WPA2 4-way handshake and CCMP encryption. A
driver has to provide the four things in `struct wifi_radio` (`wifi.h`): MAC
address, send a frame, set the channel, poll for received frames.

To exercise that code there is a simulator (`wifi_sim.c`) with two made-up
access points bridged to the Ethernet card. In the shell:

```
wifi sim
wifi scan
wifi connect Freedom-Sim freedom123
net
```

or use the **Мережа** window in the desktop. Only open and WPA2-PSK (CCMP)
networks are supported; WPA3 and enterprise networks are not.

## User-mode programs (`/bin`, ring 3)

Run any of these with `run <name> [args]` or just `<name> [args]` at the
shell. Add `&` to run in the background; `Ctrl+C` stops a foreground one.

| Program | Description |
|---|---|
| `hello` | prints a greeting |
| `cat <file>` | reads and prints a file via the `open`/`read` syscalls |
| `ls [dir]` | lists a directory via the `list` syscall |
| `notes <file>` | appends typed lines to a file; an empty line saves and exits |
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
gfx.c, font.c, gui.c     framebuffer graphics, bitmap font, desktop and windows
pci.c, nic.h             PCI scan, network driver interface
e1000.c, rtl8139.c       Ethernet drivers
net.c / net.h            network stack: ARP, IPv4, ICMP, UDP, DHCP, DNS, TCP
wifi.c, wifi_sim.c       Wi-Fi client and the simulated access points
crypto.c                 SHA-1, PBKDF2, AES, CCMP for WPA2
http.c, html.c           HTTP client, HTML parser and text layout
browser.c, netui.c       browser window, network window
klib.c / klib.h          memcpy and small string helpers
linker.ld                kernel linker script
user/                    ring-3 user programs + user-mode linker script (user.ld) + ulib.h
tests/                   host-side unit tests (run with `make test`)
iso/                     GRUB config for building a bootable ISO
```
