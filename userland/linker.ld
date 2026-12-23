ENTRY(_start)

/* one segment per permission set, so each can get its own page flags later.
   FLAGS: 4 = R, 2 = W, 1 = X */
PHDRS {
    text   PT_LOAD FLAGS(5);    /* R X */
    rodata PT_LOAD FLAGS(4);    /* R   */
    data   PT_LOAD FLAGS(6);    /* R W */
}

SECTIONS {
    /* well inside the lower half, nowhere near the user stack
       (0x00007FFFFFFFF000 downwards) or the user heap (0x0000500000000000) */
    . = 0x400000;

    .text : { *(.text .text.*) } :text

    /* page-align every segment so two segments never share a page */
    . = ALIGN(4096);
    .rodata : { *(.rodata .rodata.*) } :rodata

    . = ALIGN(4096);
    .data : { *(.data .data.*) } :data
    .bss  : { *(.bss .bss.* COMMON) } :data

    /DISCARD/ : { *(.comment) *(.eh_frame) *(.note*) }
}
