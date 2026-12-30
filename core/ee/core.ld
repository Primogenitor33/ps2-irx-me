ENTRY(core_entry)
SECTIONS {
	. = CORE_BASE;
	.text : { KEEP(*(.irxmehdr)) *(.text .text.*) *(.rodata .rodata.*) *(.data .data.*) . = ALIGN(16); }
	.bss (NOLOAD) : { __bss_start = .; *(.bss .bss.* COMMON) . = ALIGN(16); __bss_end = .; }
	ASSERT(. <= CORE_END, "EE agent too large")
	/DISCARD/ : { *(.reginfo) *(.MIPS.*) *(.pdr) *(.comment) *(.gnu.*) *(.eh_frame) *(.mdebug*) }
}
