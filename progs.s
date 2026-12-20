# Програми користувача, зібрані окремо (user/*.bin), вбудовуються в ядро і потрапляють у /bin.
.section .rodata
.global prog_hello_start
.global prog_hello_end
prog_hello_start:
    .incbin "user/hello.bin"
prog_hello_end:
.global prog_count_start
.global prog_count_end
prog_count_start:
    .incbin "user/count.bin"
prog_count_end:
.global prog_spin_start
.global prog_spin_end
prog_spin_start:
    .incbin "user/spin.bin"
prog_spin_end:
.global prog_evil_start
.global prog_evil_end
prog_evil_start:
    .incbin "user/evil.bin"
prog_evil_end:
.global prog_priv_start
.global prog_priv_end
prog_priv_start:
    .incbin "user/priv.bin"
prog_priv_end:
.global prog_cat_start
.global prog_cat_end
prog_cat_start:
    .incbin "user/cat.bin"
prog_cat_end:
.global prog_ls_start
.global prog_ls_end
prog_ls_start:
    .incbin "user/ls.bin"
prog_ls_end:
.global prog_notes_start
.global prog_notes_end
prog_notes_start:
    .incbin "user/notes.bin"
prog_notes_end:
.global prog_guess_start
.global prog_guess_end
prog_guess_start:
    .incbin "user/guess.bin"
prog_guess_end:
.global prog_badptr_start
.global prog_badptr_end
prog_badptr_start:
    .incbin "user/badptr.bin"
prog_badptr_end:
