#ifdef _WIN32
.section .rdata
#else
.section .rodata
#endif
.balign 4
.globl font_ui
font_ui:
.incbin "assets/font_ui.bin"
