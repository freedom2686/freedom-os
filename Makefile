CC = gcc
CFLAGS  = -m32 -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-tree-loop-distribute-patterns -mno-mmx -mno-sse -O2 -Wall -Wextra
UCFLAGS = $(CFLAGS) -fno-asynchronous-unwind-tables

OBJS  = boot.o isr.o kernel.o pmm.o heap.o paging.o sched.o fs.o progs.o ata.o persist.o font.o gfx.o gui.o \
        klib.o pci.o e1000.o rtl8139.o crypto.o wifi.o wifi_sim.o net.o http.o html.o browser.o netui.o
HDRS  = $(wildcard *.h)
UBINS = user/hello.bin user/count.bin user/spin.bin user/evil.bin user/priv.bin user/cat.bin user/ls.bin user/notes.bin user/badptr.bin

all: freedom.bin

%.o: %.s
	as --32 $< -o $@

%.o: %.c $(HDRS)
	$(CC) $(CFLAGS) -c $< -o $@

progs.o: $(UBINS)

user/%.bin: user/%.c user/ulib.h user/user.ld
	$(CC) $(UCFLAGS) -c user/$*.c -o user/$*.o
	ld -m elf_i386 -z noexecstack -T user/user.ld -o user/$*.elf user/$*.o
	objcopy -O binary user/$*.elf $@

freedom.bin: $(OBJS) linker.ld
	ld -m elf_i386 -z noexecstack -T linker.ld -o freedom.bin $(OBJS)

# Образ ISO (GRUB сам вмикає графічний режим 1024x768 - так система стартує на справжньому ПК)
boot_gfx.o: boot.s
	as --32 --defsym GFX=1 boot.s -o boot_gfx.o

freedom-gfx.bin: boot_gfx.o $(filter-out boot.o,$(OBJS)) linker.ld
	ld -m elf_i386 -z noexecstack -T linker.ld -o freedom-gfx.bin boot_gfx.o $(filter-out boot.o,$(OBJS))

iso: freedom.iso

freedom.iso: freedom-gfx.bin iso/grub.cfg
	rm -rf iso/root && mkdir -p iso/root/boot/grub
	cp freedom-gfx.bin iso/root/boot/freedom.bin
	cp iso/grub.cfg iso/root/boot/grub/grub.cfg
	grub-mkrescue -o freedom.iso iso/root

# Мережа QEMU: віртуальна карта (NIC=e1000, e1000e або rtl8139) за NAT, адресу дає вбудований DHCP
NIC    = e1000
QEMU   = qemu-system-i386 -nic user,model=$(NIC)

run-iso: freedom.iso disk.img
	$(QEMU) -cdrom freedom.iso -drive file=disk.img,format=raw,if=ide

# Віртуальний диск для QEMU (створюється один раз; видаліть disk.img, щоб почати з нуля)
disk.img:
	dd if=/dev/zero of=disk.img bs=1M count=16 status=none

run: freedom.bin disk.img
	$(QEMU) -kernel freedom.bin -drive file=disk.img,format=raw,if=ide

test:
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_mem.c pmm.c heap.c -o tests/test_mem && ./tests/test_mem
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_fs.c fs.c heap.c -o tests/test_fs && ./tests/test_fs
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_persist.c persist.c fs.c heap.c -o tests/test_persist && ./tests/test_persist
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_crypto.c crypto.c wifi.c wifi_sim.c -o tests/test_crypto && ./tests/test_crypto
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_web.c http.c html.c -o tests/test_web && ./tests/test_web
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_net.c net.c crypto.c -o tests/test_net && ./tests/test_net

clean:
	rm -rf iso/root freedom.iso
	rm -f *.o freedom.bin freedom-gfx.bin tests/test_mem tests/test_fs tests/test_persist tests/test_crypto tests/test_web tests/test_net user/*.o user/*.elf user/*.bin
