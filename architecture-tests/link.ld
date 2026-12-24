ENTRY(entry)
PHDRS { text PT_LOAD; note PT_NOTE; }
SECTIONS { . = 1M; .text : { *(.entry) *(.text*) } :text .rodata : { *(.rodata*) } :text
 .note : { *(.note.pvh) } :text :note .data : { *(.data*) } :text .bss : { *(.bss*) *(COMMON) } :text /DISCARD/ : { *(.comment) *(.eh_frame*) } }
