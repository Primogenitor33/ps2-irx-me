SECTIONS { . = LOADER_BASE; .text : { *(.text) *(.data) *(.rodata) *(.bss) } /DISCARD/ : { *(*) } }
