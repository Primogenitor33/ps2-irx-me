SECTIONS {
	. = EE_BASE;
	/* bss is kept inside the image, so uploading also clears it */
	.text : { *(.irxmefirst) *(.text .text.*) *(.rodata .rodata.*) *(.data .data.*) *(.sdata*) *(.bss .bss.* .sbss* COMMON) . = ALIGN(16); payload_end = .; }
	/DISCARD/ : { *(.reginfo) *(.MIPS.*) *(.pdr) *(.comment) *(.gnu.*) *(.eh_frame) *(.mdebug*) }
}
