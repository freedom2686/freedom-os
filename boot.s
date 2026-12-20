# Multiboot-заголовок + точка входу. Завантажує GRUB або QEMU (-kernel).
.set MAGIC,    0x1BADB002
.set FLAGS,    2        # біт 1: просимо інформацію про пам'ять
.set CHECKSUM, -(MAGIC + FLAGS)

.section .multiboot
.align 4
.long MAGIC
.long FLAGS
.long CHECKSUM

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
