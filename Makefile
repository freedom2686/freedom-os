CC = gcc
# -mno-red-zone обов'язковий: переривання пишуть у стек одразу під RSP. Обрізання вказівника до 32 біт - помилка, а не попередження.
BASE    = -m64 -mno-red-zone -mno-mmx -mno-sse -mno-sse2 -ffreestanding -fno-stack-protector -fcf-protection=none \
          -fno-tree-loop-distribute-patterns -fno-asynchronous-unwind-tables -O2 -Wall -Wextra \
          -Werror=pointer-to-int-cast -Werror=int-to-pointer-cast
CFLAGS  = $(BASE) -fno-pic -fno-pie
# Програми живуть вище 2 ГБ, тож адресують дані відносно RIP
UCFLAGS = $(BASE) -fpie
LDFLAGS = -m elf_x86_64 -z noexecstack -z max-page-size=0x1000

OBJS  = boot.o isr.o kernel.o pmm.o heap.o paging.o sched.o fs.o progs.o ata.o persist.o font.o gfx.o gui.o \
        klib.o pci.o e1000.o rtl8139.o crypto.o wifi.o wifi_sim.o net.o http.o html.o browser.o netui.o \
        bignum.o p256.o x25519.o rsa.o asn1.o x509.o roots.o rtc.o tls.o url.o cookie.o inflate.o img.o webp.o \
        raster.o text.o fonts.o svg.o paint.o ui.o apps.o calc.o png.o clock.o clockui.o \
        blk.o part.o fat.o ntfs.o vfs.o disk.o diskui.o \
        pool.o dom.o css.o layout.o page.o js.o jsparse.o jslib.o jsregex.o jsdom.o jsprelude.o
HDRS  = $(wildcard *.h)
UBINS = user/hello.bin user/count.bin user/spin.bin user/evil.bin user/priv.bin user/cat.bin user/ls.bin user/notes.bin user/badptr.bin

all: freedom.bin

%.o: %.s
	as --64 $< -o $@

%.o: %.c $(HDRS)
	$(CC) $(CFLAGS) -c $< -o $@

# Числа JavaScript - це double: лише рушію дозволено SSE2 (стан FPU планувальник зберігає для кожної задачі)
js.o jsparse.o jslib.o jsregex.o jsdom.o: CFLAGS += -msse -msse2 -mfpmath=sse

progs.o: $(UBINS)
jsprelude.o: jslib.js
fonts.o: $(wildcard fonts/*.ttf)

user/%.bin: user/%.c user/ulib.h user/user.ld
	$(CC) $(UCFLAGS) -c user/$*.c -o user/$*.o
	ld $(LDFLAGS) -T user/user.ld -o user/$*.elf user/$*.o
	objcopy -O binary user/$*.elf $@

# Код 64-бітний, але файл перепаковуємо в ELF32: qemu -kernel не приймає ELF64 для Multiboot 1
freedom.bin: $(OBJS) linker.ld
	ld $(LDFLAGS) -T linker.ld -o freedom.elf $(OBJS)
	objcopy -O elf32-i386 freedom.elf freedom.bin

# Образ ISO (GRUB сам вмикає графічний режим 1024x768 - так система стартує на справжньому ПК)
boot_gfx.o: boot.s
	as --64 --defsym GFX=1 boot.s -o boot_gfx.o

freedom-gfx.bin: boot_gfx.o $(filter-out boot.o,$(OBJS)) linker.ld
	ld $(LDFLAGS) -T linker.ld -o freedom-gfx.elf boot_gfx.o $(filter-out boot.o,$(OBJS))
	objcopy -O elf32-i386 freedom-gfx.elf freedom-gfx.bin

iso: freedom.iso

freedom.iso: freedom-gfx.bin iso/grub.cfg
	rm -rf iso/root && mkdir -p iso/root/boot/grub
	cp freedom-gfx.bin iso/root/boot/freedom.bin
	cp iso/grub.cfg iso/root/boot/grub/grub.cfg
	grub-mkrescue -o freedom.iso iso/root

# Мережа QEMU: віртуальна карта (NIC=e1000, e1000e або rtl8139) за NAT, адресу дає вбудований DHCP
NIC    = e1000
# Пам'ять і диск віртуального комп'ютера в мегабайтах: make run MEM=4096 DISK=2048
MEM    = 2048
DISK   = 1024
QEMU   = qemu-system-x86_64 -accel kvm -accel tcg -m $(MEM) -nic user,model=$(NIC) $(if $(HDB),-drive file=$(HDB),format=$(HDBFMT),if=ide,index=1)
# Другий диск - готовий образ, наприклад із розділами Windows: make run HDB=disk2.img (для VHD: HDBFMT=vpc, VHDX: vhdx)
HDB    =
HDBFMT = raw

run-iso: freedom.iso disk
	$(QEMU) -cdrom freedom.iso -drive file=disk.img,format=raw,if=ide

# Віртуальний диск для QEMU: створюється один раз, менший за DISK - збільшується, вміст лишається (видаліть disk.img, щоб почати з нуля)
disk:
	truncate -s '>$(DISK)M' disk.img

run: freedom.bin disk
	$(QEMU) -kernel freedom.bin -drive file=disk.img,format=raw,if=ide

# Збирач сміття переглядає стек C, тому локальні змінні мають лежати на справжньому стеку, а не на підставному стеку ASan
JSAN = -fsanitize=address,undefined --param asan-use-after-return=0
JSRC = js.c jsparse.c jslib.c jsregex.c jsdom.c jsprelude.s
PAGE = page.c layout.c svg.c raster.c css.c dom.c html.c pool.c img.c webp.c inflate.c url.c $(JSRC)

test:
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_mem.c pmm.c heap.c -o tests/test_mem && ./tests/test_mem
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_fs.c fs.c heap.c -o tests/test_fs && ./tests/test_fs
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_disk.c blk.c part.c fat.c ntfs.c vfs.c fs.c heap.c inflate.c -o tests/test_disk && ./tests/test_disk
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_persist.c persist.c fs.c heap.c -o tests/test_persist && ./tests/test_persist
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_crypto.c crypto.c wifi.c wifi_sim.c -o tests/test_crypto && ./tests/test_crypto
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_web.c http.c url.c cookie.c html.c inflate.c -o tests/test_web && ./tests/test_web
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_net.c net.c crypto.c -o tests/test_net && ./tests/test_net
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_bignum.c bignum.c -o tests/test_bignum && ./tests/test_bignum
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_p256.c p256.c bignum.c -o tests/test_p256 && ./tests/test_p256
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_p384.c p256.c bignum.c -o tests/test_p384 && ./tests/test_p384
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_rsa.c rsa.c bignum.c -o tests/test_rsa && ./tests/test_rsa
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_x25519.c x25519.c bignum.c -o tests/test_x25519 && ./tests/test_x25519
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_asn1.c asn1.c -o tests/test_asn1 && ./tests/test_asn1
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_x509.c x509.c asn1.c rsa.c p256.c bignum.c crypto.c -o tests/test_x509 && ./tests/test_x509
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_roots.c roots.c x509.c asn1.c rsa.c p256.c bignum.c crypto.c -o tests/test_roots && ./tests/test_roots
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_img.c img.c webp.c png.c inflate.c -o tests/test_img && ./tests/test_img
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_text.c text.c raster.c fonts.s -o tests/test_text && ./tests/test_text
	gcc -O1 -g -Wall $(JSAN) tests/test_paint.c paint.c text.c fonts.s $(PAGE) -o tests/test_paint && ./tests/test_paint
	gcc -O1 -g -Wall $(JSAN) tests/test_js.c $(JSRC) dom.c css.c html.c pool.c -o tests/test_js && ./tests/test_js
	gcc -O1 -g -Wall $(JSAN) tests/test_page.c tests/text_stub.c $(PAGE) -o tests/test_page && ./tests/test_page
	gcc -O1 -g -Wall -fsanitize=address,undefined -DRTC_FAKE_PORTS tests/test_clock.c clock.c rtc.c fs.c heap.c -o tests/test_clock && ./tests/test_clock
	gcc -O1 -g -Wall -fsanitize=address,undefined tests/test_calc.c calc.c -o tests/test_calc && ./tests/test_calc
	gcc -O1 -g -Wall -fsanitize=address,undefined -DGFX_FAKE_PORTS -no-pie tests/test_gui.c gfx.c font.c fs.c blk.c part.c fat.c ntfs.c vfs.c disk.c diskui.c heap.c ui.c apps.c calc.c clock.c clockui.c png.c paint.c text.c raster.c fonts.s img.c webp.c inflate.c -o tests/test_gui && ./tests/test_gui

clean:
	rm -rf iso/root freedom.iso
	rm -f *.o *.elf freedom.bin freedom-gfx.bin tests/test_mem tests/test_fs tests/test_persist tests/test_crypto tests/test_web tests/test_net tests/test_bignum tests/test_p256 tests/test_rsa tests/test_x25519 tests/test_asn1 tests/test_x509 tests/test_p384 tests/test_roots tests/test_gui tests/test_img tests/test_text tests/test_paint tests/test_calc tests/test_js tests/test_page tests/test_clock tests/test_disk user/*.o user/*.elf user/*.bin
