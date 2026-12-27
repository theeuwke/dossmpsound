ENTRY(hv_start)
SECTIONS
{
    . = 0xFFFFFFFF80000000;
    .text : { *(.text.entry) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) __ctors = .; *(.init_array*) __ctors_end = .; }
    .bss (NOLOAD) : { __bss_start = .; *(.bss .bss.*) *(COMMON) __bss_end = .; }
    /DISCARD/ : { *(.note*) *(.comment) *(.eh_frame*) }
}
ASSERT(__bss_end <= 0xFFFFFFFF806E0000, "hypervisor image runs into the stacks")
ASSERT(__ctors == __ctors_end, "a C++ global needs a constructor at start-up, which nothing runs: make it constant-initialised")
