.section .rodata
.global pph_shellui_elf_start
.global pph_shellui_elf_end
pph_shellui_elf_start:
    .incbin "pph_shellui.elf"
pph_shellui_elf_end:
