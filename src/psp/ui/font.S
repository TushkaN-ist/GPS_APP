#ifdef _WIN32
.section .rdata
#else
.section .rodata
#endif
.balign 4
.globl font_data
font_data:
.incbin "assets/font.bin"
