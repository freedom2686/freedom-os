# Частина бібліотеки JavaScript, написана самою мовою (jslib.js), вбудовується в ядро як текст.
.section .rodata
.global js_prelude_start
.global js_prelude_end
js_prelude_start:
    .incbin "jslib.js"
js_prelude_end:
