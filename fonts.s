# Шрифти браузера вбудовуються в ядро (походження і ліцензії - fonts/README.txt).
.section .rodata
.global font_sans
.global font_sans_end
.global font_bold
.global font_bold_end
.global font_mono
.global font_mono_end
.balign 4
font_sans:
    .incbin "fonts/sans.ttf"
font_sans_end:
.balign 4
font_bold:
    .incbin "fonts/bold.ttf"
font_bold_end:
.balign 4
font_mono:
    .incbin "fonts/mono.ttf"
font_mono_end:
