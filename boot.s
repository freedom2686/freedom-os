# Multiboot-заголовок + точка входу. Завантажує GRUB або QEMU (-kernel).
.set MAGIC,    0x1BADB002
.ifdef GFX
.set FLAGS,    6        # біт 1: інформація про пам'ять; біт 2: просимо від GRUB графічний режим
.else
.set FLAGS,    2        # біт 1: просимо інформацію про пам'ять
.endif
.set CHECKSUM, -(MAGIC + FLAGS)

.section .multiboot
.align 4
.long MAGIC
.long FLAGS
.long CHECKSUM
.ifdef GFX
.long 0, 0, 0, 0, 0     # поля адрес (не використовуються)
.long 0, 1024, 768, 32  # лінійний графічний режим 1024x768x32
.endif

.section .bss
.align 16
stack_bottom:
.skip 16384
stack_top:

.section .text
.global _start
_start:
    mov $stack_top, %esp
    push %ebx            # аргумент 2: вказівник на multiboot info
    push %eax            # аргумент 1: magic
    call kernel_main
    cli
1:  hlt
    jmp 1b
