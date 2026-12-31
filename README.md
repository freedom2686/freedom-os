# Freedom OS

A small x86-64 (64-bit) teaching kernel written from scratch in C and assembly.
Boots via Multiboot (GRUB or QEMU `-kernel`), brings up IRQs, paging, a
preemptive task scheduler, a RAM file system with optional disk persistence,
ring 3 (user-mode) processes with a small syscall ABI, a graphical desktop,
a TCP/IP network stack and a simple web browser.

## Features

- Multiboot-compliant boot (`boot.s`) — runs under GRUB or `qemu -kernel`, switches the CPU from 32-bit protected mode to long mode
- Interrupts: PIC remap, IRQ0 timer, IRQ1 keyboard (`isr.s`, `kernel.c`)
- Memory: physical page allocator (`pmm.c`), heap allocator (`heap.c`), 4-level paging (`paging.c`)
- Preemptive scheduler with kernel tasks and user (ring 3) processes (`sched.c`)
- In-RAM file system with directories, files, copy/remove (`fs.c`, `fs.h`)
- ATA/IDE disk driver with DMA (`ata.c`) with a simple on-disk persistence format (`persist.c`) — the file system can be saved to and loaded from a real/virtual disk
- GPT and MBR partition tables, FAT32 (read and write) and NTFS (read-only) volumes on up to four IDE disks — see below
- Ring 3 user programs with a syscall interface over `int 0x80` (`user/`)
- A built-in interactive shell (type commands at the prompt after boot)
- Graphical desktop (`gui`) with windows, right-click menus, files, notes, a calculator, a painting program and Ukrainian input — see below
- Ethernet (Intel e1000/e1000e, Realtek RTL8139) with ARP, IPv4, ICMP, UDP, DHCP, DNS and a TCP client
- TLS 1.2 (ECDHE/X25519 + AES-128-GCM, RSA/ECDSA-P256/P384 certificates, ~24 embedded root CAs) — see below
- Web browser in the desktop: HTML, CSS, JavaScript, PNG/JPEG/GIF/BMP pictures, HTTP and HTTPS; `web` (text only) and `get` in the shell
- Prototype Wi-Fi client (802.11 + WPA2-PSK), currently only with a **simulated** radio — see below

## Requirements

Build and run on Linux (or WSL) with:

- `gcc`, `make` and `as`/`ld`/`objcopy` for x86-64 (`build-essential` on Debian/Ubuntu)
- `qemu-system-x86_64` to run the kernel (`qemu-system-x86`)
- `grub-mkrescue` + `xorriso` (only needed for the `iso`/`run-iso` targets; `grub-pc-bin`, `grub-common`, `xorriso`)

The computer needs a 64-bit CPU and BIOS (or CSM) boot; on a 32-bit CPU the kernel prints a message and stops.

## Building and running

```sh
make            # builds freedom.bin (kernel) and all user/*.bin programs
make run        # boots freedom.bin directly in QEMU: 2 GB of RAM, a 1 GB virtual disk (disk.img), a network card
make run MEM=4096 DISK=2048   # same with 4 GB of RAM and a 2 GB disk (sizes in megabytes)
make run HDB=other.img # attach a second disk; add HDBFMT=vhdx or vpc for a Windows VHDX/VHD file
make run NIC=rtl8139   # same with another card: e1000 (default), e1000e, rtl8139
make iso        # builds a bootable freedom.iso via GRUB
make run-iso    # boots freedom.iso in QEMU
make test       # builds and runs the host-side unit tests (tests/*.c) with ASan/UBSan
make clean      # removes all build artifacts
```

`make run` creates `disk.img` on first run and attaches it as an IDE drive. An
existing smaller image is enlarged; its files are kept. The file system stays purely in RAM until you `format`
and `sync` it to disk (see below) — nothing is written to `disk.img` unless
you do that explicitly.

## Using the shell

After boot you get a prompt. Type `help` for a summary, or `help fs` /
`help disk` / `help mem` / `help prog` for the topics below. Commands are case-sensitive
and take the rest of the line as their argument.

### General

| Command | Description |
|---|---|
| `help [fs\|disk\|mem\|prog\|net]` | show command help (overall or by topic) |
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
| `peek <hex>` | read a 32-bit value at a (64-bit) memory address (e.g. `peek 0` to trigger a page fault) |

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
| `cp [-r] <src> <dst>` | copy a file or (`-r`) a folder; names with spaces go in quotes |
| `rm [-r] <path>` | remove a file or folder (`-r`: folder together with its contents) |
| `tree` | print the whole file system tree |
| `df` | used and free space, in RAM and on every open partition |
| `disk` | disk/storage status (model, size, whether it's formatted) |
| `sync` | save the in-RAM file system to disk immediately (also happens automatically) |
| `format yes` | turn the whole first disk into a Freedom OS volume (**erases it**); refuses if the disk has partitions or a foreign file system |

### Disks and partitions

| Command | Description |
|---|---|
| `disks` | list disks, partitions and what is on them |
| `part <disk> new gpt\|mbr yes` | create an empty partition table (**erases the whole disk**) |
| `part <disk> add <MB\|all> [fat32\|freedom\|linux\|ntfs] [name]` | add a partition in free space |
| `part <disk> del <number> yes` | delete a partition |
| `mkfs fat32\|freedom <partition> [label] yes` | format a partition (**erases it**) |

Without the final `yes` these commands only say what would be erased.

### Network

| Command | Description |
|---|---|
| `net` | show network cards, addresses, link state |
| `net dhcp` | ask for an address again (DHCP also runs automatically) |
| `net static <ip> <mask> <gateway> <dns>` | set the address by hand |
| `ping <host>` | check whether a host answers |
| `dns <host>` | look up the IP address of a name |
| `web <url>` | print a web page as text (`http://` or `https://`) |
| `get <url> <file>` | download a file (up to 16 MB, `http://` or `https://`) |
| `wifi` | Wi-Fi state |
| `wifi scan`, `wifi connect <name> [password]`, `wifi disconnect` | use a wireless network |
| `wifi sim [off]` | turn the simulated radio and access points on or off |
| `lspci` | list PCI devices (vendor:device IDs) |

Ctrl+C cancels a running network command.

## Desktop

Type `gui` in the shell. The **Freedom OS** button on the taskbar opens the menu:

| Program | What it does |
|---|---|
| **Браузер** | web browser, see the next section |
| **Файли** | folders and files; double-click opens a text in Notes and a picture in Freedom Draw |
| **Блокнот** | text editor; Ctrl+S saves |
| **Калькулятор** | decimal arithmetic without binary rounding errors (0.1 + 0.2 is exactly 0.3), percent, up to 15 digits; works from the keyboard too |
| **Freedom Draw** | 640x400 sheet: pencil, eraser, line, rectangle, ellipse, fill, 4 widths, 18 colours, 6 steps of undo (Ctrl+Z). Saves PNG to `/home/user`; opens PNG, JPEG, GIF, BMP, WebP and ICO |
| **Диски** | disks and their partitions: a map, free space, creating, formatting and deleting partitions, new GPT or MBR tables. Everything that erases data asks first |
| **Вигляд** | desktop font (Fixel, Arsenal or Roboto), one of four wallpapers and the screen resolution (800×600, 1024×768, 1280×720, 1280×1024, 1600×900, 1920×1080; switching needs QEMU or VirtualBox); the choice is kept in `/home/user/.look` |
| **Дата й час** | clock and date, sync with the board clock (RTC) or an NTP server, 16 time zones with daylight saving; opens from the menu or by clicking the taskbar clock. Shell: `date [sync\|rtc]`, `tz [zone]`. The choice is kept in `/home/user/.clock` |

The right mouse button opens a menu for whatever is under the pointer: the
desktop, a window title, a taskbar button, a file, text, a drawing, a link.
In **Файли**, Ctrl+C and Ctrl+V (or the menu) copy files and folders, also between
disks; copying runs in the background and Esc cancels it. Elsewhere
Ctrl+C and Ctrl+V copy and paste text between the calculator, Notes and the
address bar (in Notes, Ctrl+C copies the whole text: there is no selection yet).
Alt+Shift switches between English and Ukrainian input.

There can be up to 1024 files and folders, one file can be up to 64 MB, and all
files together can take almost half of the disk (two copies are kept, so that a
power failure never damages both). Files live in RAM while the system runs.
They survive a reboot only if the disk has been formatted for Freedom OS
(`format yes`) or has a Freedom OS partition. Notes opens only the first 4 KB of a file and refuses to save
over a longer one.

## Disks, partitions, FAT32 and NTFS

Disks are named `hda`–`hdd`, partitions `hda1`, `hda2`... FAT and NTFS partitions
open by themselves at boot in `/mnt/hda1` and so on; the file commands, Файли,
Notes and Freedom Draw work with them. Programs from `/bin` see only the files in RAM.

| | Read | Write | Create |
|---|---|---|---|
| GPT, MBR (with logical partitions) | yes | yes | yes |
| FAT32, FAT16, FAT12 | yes | yes | yes (FAT32; FAT16 for partitions under 33 MB) |
| NTFS | yes | **no** | no |
| exFAT, ext4, BitLocker... | recognised only | no | no |

**NTFS is read-only on purpose.** Changing it safely means keeping its journal,
indexes and security data consistent; a mistake there would destroy somebody's
Windows disk. To move files to Windows, use a FAT32 partition. Compressed and
sparse NTFS files can be read; encrypted (EFS) and cloud-only (OneDrive) files,
symbolic links and files packed with `compact /exe` cannot.

A damaged main GPT is replaced by its backup copy from the end of the disk, and
the next change repairs both. On FAT, a file being replaced keeps its old
contents until the new ones are completely written.

To keep your own files on a partitioned disk, make a partition for them:

```
part hda new gpt yes          (erases hda!)
part hda add 1000 freedom
mkfs freedom hda1 yes
part hda add all fat32
mkfs fat32 hda2 DATA yes
```

If several Freedom OS volumes are found at boot, the most recently saved one is used.

Only IDE (ATA) disks are supported: no SATA in AHCI mode, NVMe or USB sticks. In a virtual machine
attach disk images as IDE. Try this on images or copies, not on your only
copy of important data: the code is tested (`tests/test_disk.c` cuts the power in
the middle of writes and mounts thousands of damaged volumes) but young.

## Browser

Start the desktop (`gui`), open the menu and choose **Браузер**. Type an address
or search words and press Enter. Arrows, PageUp/PageDown, Home/End, Space, the
mouse wheel and the scrollbar scroll; F5 reloads; Backspace goes back.

The button next to the address switches the search engine: DuckDuckGo (the
default), Bing or Google. Queries go to that third-party service. Google usually
answers this browser with a CAPTCHA, which it cannot solve, so expect results
only from the other two. The **JS** button turns scripts off and on (and reloads
the page). `about:log` shows messages and errors from the previous page's
scripts.

Everything is written from scratch for this kernel:

- **CSS** (`css.c`, `layout.c`): selectors, cascade, variables, `calc()`, media
  queries, `@supports`, box model, floats, positioning, flexbox, grid, tables,
  lists, `::before`/`::after`
- **Drawing** (`paint.c`, `raster.c`, `text.c`): smooth proportional text at any
  size, rounded corners, shadows, gradients, transparency, `object-fit`
- **JavaScript** (`js*.c`, `jslib.js`): most of ES2017 plus common newer syntax
  (classes with private fields, `async`/`await`, generators, `?.`, `??`), a
  garbage collector, the DOM, events, timers, `fetch`. jQuery, React 18, Vue 2,
  Preact, Lodash, D3, Bootstrap and Moment were tried and work
- **Pictures** (`img.c`, `webp.c`, `svg.c`): PNG, JPEG (including progressive),
  GIF (animated), BMP, ICO, WebP (first frame only) and SVG (no text, filters or
  masks)
- GET and POST forms, and **cookies** (`cookie.c`): kept in memory until shutdown
  and never sent to, or accepted from, other sites embedded in a page

The fonts are cut-down copies of Roboto, Fixel, Arsenal and DejaVu Sans Mono;
see `fonts/README.txt` for their licences.

Not supported: video and sound, AVIF, web fonts and icon fonts, JavaScript
modules (`import`/`export`), `BigInt`, `<canvas>` (scripts may use a 2D context,
but nothing is drawn), CSS animations (only their final state
is shown), `:hover`, scrolling inside a page element, file uploads. Sites built
entirely on modules stay partly empty. Limits per page: 16 MB per file, 400
pictures, 96 scripts; a script that runs for 10 seconds without a pause is
stopped, and so are all scripts of a page that runs out of memory. A page may use
up to three quarters of the kernel heap (at most 2.4 GB); 2 GB of RAM is
recommended for large sites.

**Security.** The browser runs inside the kernel (ring 0), so there is no
sandbox: a memory bug in the page, picture or script code could be used by a
hostile page to take over the whole system. The code is fuzzed with sanitizers
in `make test`, but it has not been reviewed. Scripts can only read responses
from the same site or ones that allow it (CORS), and an `https://` page never
loads anything over plain `http://`. Turn JS off for sites you don't trust.

## HTTPS / TLS (`tls.c`, `x509.c`, `roots.c`, `crypto.c`, `bignum.c`, `p256.c`, `x25519.c`, `rsa.c`, `asn1.c`)

A TLS 1.2 client written from scratch for this kernel, used by the browser and
by `web`/`get` in the shell. It is a prototype: it has been checked against
real sites (see below) and against known-answer test vectors for every crypto
primitive, but it has **not been security-reviewed**, so don't rely on it for
anything sensitive.

What it supports:

- Key exchange: ECDHE with X25519 (RFC 7748) or P-256 — no RSA key exchange, no
  TLS 1.3. The P-256 code is not constant-time; its keys are used once
- Cipher: AES-128-GCM only — no CBC, no ChaCha20, no AES-256
- Certificates: RSA or ECDSA (P-256 or P-384) public keys, signed with
  SHA-256 or SHA-384 in any combination — RSA-PSS and other curves are rejected
- A chain of up to 6 certificates is validated up to one of about two dozen
  embedded root CAs (`roots.c`): ISRG/Let's Encrypt (including its newer
  "Root YR"/"Root YE" generation, fetched directly since it predates the
  current Mozilla bundle), Amazon, DigiCert, GlobalSign, Sectigo/USERTrust,
  Google Trust Services, Microsoft, SSL.com, GoDaddy and COMODO. An unknown
  issuer just means that root isn't embedded, not necessarily something
  suspicious. There is no revocation checking (no OCSP, no CRLs)
- Hostname matching (including one leading `*.` wildcard) and certificate
  expiry, using the real-time clock (`rtc.c`, CMOS) — if the clock looks
  unset, expiry just isn't checked rather than failing every connection
- A cross-signed root (an older root signing a newer one for backward
  compatibility, e.g. ISRG Root X1 → Root YR, or GlobalSign → GTS Root R1) is
  recognized directly from the embedded copy, without needing to validate the
  older cross-sign itself — the same shortcut real browsers take

Tested end to end (real handshake, real certificate chain, real page) against
`example.com`, `www.debian.org`, `www.google.com`, `www.apple.com`,
`www.amazon.com`, `www.microsoft.com`, `www.python.org`, Wikipedia, GitHub,
YouTube, BBC, Reddit and about a dozen Ukrainian sites.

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
and loaded as a flat binary at a fixed user-mode address (`0x8000000000`).

## Syscall ABI (`user/ulib.h`)

User programs talk to the kernel through `int 0x80` (syscall number in
`RAX`, up to three arguments in `RDI`/`RSI`/`RDX`, return value in `RAX`):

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

## Memory map

Addresses are virtual; the kernel maps RAM one to one, so there they equal physical addresses.

| Address | Contents |
|---|---|
| `0` | not mapped (catches null pointers) |
| `0x100000` (1 MB) | kernel, then the page bitmap and the kernel heap (almost all free memory) |
| end of RAM, up to 3 GB | 8–64 MB of pages for page tables and user programs |
| 3–4 GB | device memory: framebuffer, network card |
| 4 GB – 128 GB | second part of the kernel heap, if the computer has that much RAM |
| `0x8000000000` (512 GB) | user program: code and data, 16 KB stack at the top of a 4 MB window |

Everything below 512 GB is ring 0 only and shared by all address spaces; each process has its own entry in the
top-level page table (PML4) for its window.

## Project layout

```
boot.s, isr.s, progs.s   assembly: boot entry, interrupt stubs, embedded user binaries
kernel.c                 shell, drivers glue, command dispatch
sched.c / sched.h        task scheduler, process management, syscalls
fs.c / fs.h              in-RAM file system
ata.c / ata.h            IDE/ATA disk driver (four disks, LBA48, DMA with a slow fallback)
blk.c, part.c            sector access with a cache; GPT and MBR partition tables
fat.c, ntfs.c, vol.h     FAT12/16/32 and NTFS (read-only) drivers and their common interface
vfs.c / vfs.h            one set of paths for files in RAM and on partitions; copying
disk.c, diskui.c         disks, mounting, partition actions; the Диски window
clock.c, clockui.c       system time, NTP, time zones; the date and time window
persist.c / persist.h    on-disk persistence format for the file system
pmm.c, heap.c, paging.c  physical memory, heap, and virtual memory
mem.h                    shared memory/paging declarations
gfx.c, font.c, gui.c     framebuffer graphics, bitmap font, desktop and windows
pci.c, nic.h             PCI scan, network driver interface
e1000.c, rtl8139.c       Ethernet drivers
net.c / net.h            network stack: ARP, IPv4, ICMP, UDP, DHCP, DNS, TCP
wifi.c, wifi_sim.c       Wi-Fi client and the simulated access points
crypto.c                 SHA-1/256/384, HMAC, PBKDF2, AES (+GCM/CCM), TLS PRF
bignum.c, x25519.c       big-integer math (RSA/ECDSA), X25519 (ECDHE)
p256.c, rsa.c            ECDSA (P-256/P-384) and RSA (PKCS#1 v1.5) signature checks, P-256 ECDHE
asn1.c, x509.c           DER parser and X.509 certificate chain validation
roots.c, roots_data.h    embedded trusted root CA certificates
rtc.c                    CMOS real-time clock (for certificate expiry checks)
tls.c                    TLS 1.2 client: record layer, ECDHE handshake, AES-GCM
http.c, html.c           HTTP/HTTPS client, HTML parser and text layout
ui.c                     shared look of the windows: text, buttons, icons, mouse pointers, clipboard
apps.c, calc.c           calculator and painting windows; calculator arithmetic
png.c                    PNG encoder (with DEFLATE compression)
browser.c, netui.c       browser window, network window
page.c                   a live page: load order, events, forms, scripts <-> window
dom.c, css.c, layout.c   HTML tree, style sheets, layout into a list of things to draw
img.c, webp.c, svg.c      picture decoders; vp8_tab.h holds the VP8 tables (tools/vp8tab.py)
paint.c, raster.c, text.c drawing a laid-out page, anti-aliased shapes, TrueType fonts (fonts/)
inflate.c, cookie.c       DEFLATE and gzip; cookies
js.c, jsparse.c          JavaScript: values, garbage collector, execution; parser
jslib.c, jsregex.c       built-in objects, regular expressions
jsdom.c, jslib.js        script access to the page; the part of the library written in JavaScript
pool.c, url.c            per-page memory pool, URL parsing
klib.c / klib.h          memcpy and small string helpers
linker.ld                kernel linker script
user/                    ring-3 user programs + user-mode linker script (user.ld) + ulib.h
tests/                   host-side unit tests (run with `make test`)
iso/                     GRUB config for building a bootable ISO
```
