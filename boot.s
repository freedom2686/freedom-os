# Multiboot-заголовок + точка входу. Завантажує GRUB або QEMU (-kernel).
# Завантажувач передає керування у 32-бітному захищеному режимі без сторінок. Тут будуємо тимчасові
# таблиці (перші 4 ГБ "один до одного", сторінки 2 МБ), вмикаємо long mode і переходимо у 64-бітний код.
.set MAGIC,    0x1BADB002
.ifdef GFX
.set FLAGS,    6        # біт 1: інформація про пам'ять; біт 2: просимо від GRUB графічний режим
.else
.set FLAGS,    2        # біт 1: просимо інформацію про пам'ять
.endif
.set CHECKSUM, -(MAGIC + FLAGS)

.section .multiboot, "a"
.align 4
.long MAGIC
.long FLAGS
.long CHECKSUM
.ifdef GFX
.long 0, 0, 0, 0, 0     # поля адрес (не використовуються)
.long 0, 1024, 768, 32  # лінійний графічний режим 1024x768x32
.endif

.section .bss
.align 4096
boot_pml4: .skip 4096
boot_pdpt: .skip 4096
boot_pd:   .skip 4096 * 4       # 4 каталоги по 512 записів = 4 ГБ
.align 16
stack_bottom:
.skip 32768
stack_top:

.section .rodata
.align 8
boot_gdt:
    .quad 0
    .quad 0x00AF9A000000FFFF    # 0x08: 64-бітний код, ring 0
    .quad 0x00CF92000000FFFF    # 0x10: дані, ring 0
boot_gdt_ptr:
    .word boot_gdt_ptr - boot_gdt - 1
    .long boot_gdt
no_lm_msg:
    .asciz "Freedom OS needs a 64-bit (x86-64) CPU"

.section .text
.code32
.global _start
_start:
    cli
    cld
    mov $stack_top, %esp
    mov %eax, %edi              # аргумент 1: magic (cpuid не чіпає EDI та ESI)
    mov %ebx, %esi              # аргумент 2: вказівник на multiboot info

    mov $0x80000000, %eax       # чи вміє процесор long mode?
    cpuid
    cmp $0x80000001, %eax
    jb no_long_mode
    mov $0x80000001, %eax
    cpuid
    bt $29, %edx
    jnc no_long_mode

    movl $boot_pdpt + 3, boot_pml4         # 3 = присутня + запис
    mov $boot_pd + 3, %eax
    mov $boot_pdpt, %edx
1:  mov %eax, (%edx)
    add $4096, %eax
    add $8, %edx
    cmp $boot_pdpt + 32, %edx
    jne 1b
    mov $0x83, %eax                        # 0x80 = велика сторінка 2 МБ
    xor %ecx, %ecx
2:  mov %eax, boot_pd(,%ecx,8)
    add $0x200000, %eax
    inc %ecx
    cmp $2048, %ecx
    jne 2b

    mov %cr4, %eax
    or $0x20, %eax                         # PAE
    mov %eax, %cr4
    mov $boot_pml4, %eax
    mov %eax, %cr3
    mov $0xC0000080, %ecx                  # EFER
    rdmsr
    or $0x100, %eax                        # LME
    wrmsr
    mov %cr0, %eax
    or $0x80010000, %eax                   # PG + WP
    mov %eax, %cr0
    lgdt boot_gdt_ptr
    ljmp $0x08, $start64

no_long_mode:
    mov $no_lm_msg, %esi
    mov $0xB8000, %edx
    mov $0x4F, %ah
3:  lodsb
    test %al, %al
    jz 4f
    mov %ax, (%edx)
    add $2, %edx
    jmp 3b
4:  hlt
    jmp 4b

.code64
start64:
    mov $0x10, %eax
    mov %eax, %ds
    mov %eax, %es
    mov %eax, %fs
    mov %eax, %gs
    mov %eax, %ss
    lea stack_top(%rip), %rsp
    mov %edi, %edi                         # старші половини після зміни режиму не визначені
    mov %esi, %esi
    call kernel_main
    cli
5:  hlt
    jmp 5b
