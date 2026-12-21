CC = gcc
CFLAGS  = -m32 -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-tree-loop-distribute-patterns -O2 -Wall -Wextra
UCFLAGS = $(CFLAGS) -fno-asynchronous-unwind-tables

OBJS  = boot.o isr.o kernel.o pmm.o heap.o paging.o sched.o fs.o progs.o ata.o persist.o font.o gfx.o gui.o
UBINS = user/hello.bin user/count.bin user/spin.bin user/evil.bin user/priv.bin user/cat.bin user/ls.bin user/notes.bin user/guess.bin user/badptr.bin

all: freedom.bin

%.o: %.s
	as --32 $< -o $@

%.o: %.c mem.h sched.h fs.h ata.h persist.h console.h gfx.h gui.h font.h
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

run-iso: freedom.iso disk.img
	qemu-system-i386 -cdrom freedom.iso -drive file=disk.img,format=raw,if=ide

# Віртуальний диск для QEMU (створюється один раз; видаліть disk.img, щоб почати з нуля)
disk.img:
	dd if=/dev/zero of=disk.img bs=1M count=16 status=none

run: freedom.bin disk.img
	qemu-system-i386 -kernel freedom.bin -drive file=disk.img,format=raw,if=ide

test:
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_mem.c pmm.c heap.c -o tests/test_mem && ./tests/test_mem
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_fs.c fs.c heap.c -o tests/test_fs && ./tests/test_fs
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_persist.c persist.c fs.c heap.c -o tests/test_persist && ./tests/test_persist

clean:
	rm -rf iso/root freedom.iso
	rm -f *.o freedom.bin freedom-gfx.bin tests/test_mem tests/test_fs tests/test_persist user/*.o user/*.elf user/*.bin
