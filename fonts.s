# Шрифти стільниці й браузера вбудовуються в ядро (походження і ліцензії - fonts/README.txt).
.section .rodata
.balign 4
.global font_sans
.global font_sans_end
font_sans:
    .incbin "fonts/sans.ttf"
font_sans_end:
.balign 4
.global font_bold
.global font_bold_end
font_bold:
    .incbin "fonts/bold.ttf"
font_bold_end:
.balign 4
.global font_mono
.global font_mono_end
font_mono:
    .incbin "fonts/mono.ttf"
font_mono_end:
.balign 4
.global font_fixel
.global font_fixel_end
font_fixel:
    .incbin "fonts/fixel.ttf"
font_fixel_end:
.balign 4
.global font_fixelb
.global font_fixelb_end
font_fixelb:
    .incbin "fonts/fixelb.ttf"
font_fixelb_end:
.balign 4
.global font_arsenal
.global font_arsenal_end
font_arsenal:
    .incbin "fonts/arsenal.ttf"
font_arsenal_end:
.balign 4
.global font_arsenalb
.global font_arsenalb_end
font_arsenalb:
    .incbin "fonts/arsenalb.ttf"
font_arsenalb_end:
