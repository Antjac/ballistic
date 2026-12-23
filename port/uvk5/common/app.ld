/* Ballistic paged overlay app: the resident root (code, constants, data and
 * BSS) and a window for one leaf at a time share the 4 KiB workspace. */
APP_VMA       = DEFINED(APP_VMA) ? APP_VMA : 0x20000280;
APP_LENGTH    = 0x1000;
LEAF_WIN_SIZE = DEFINED(LEAF_WIN_SIZE) ? LEAF_WIN_SIZE : 0x480;
LEAF_WIN_VMA  = APP_VMA + APP_LENGTH - LEAF_WIN_SIZE;

ENTRY(app_main)

MEMORY { APP (rwx) : ORIGIN = APP_VMA, LENGTH = APP_LENGTH }

SECTIONS {
    .app APP_VMA : {
        KEEP(*(.text.entry))
        EXCLUDE_FILE(*leaf_*.o) *(.text .text.*)
        EXCLUDE_FILE(*leaf_*.o) *(.rodata .rodata.*)
        . = ALIGN(4);
        *(.data .data.*)
        . = ALIGN(4);
        *(.bss .bss.* COMMON)
        . = ALIGN(4);
    } > APP

    __app_end = .;
    ASSERT(__app_end <= LEAF_WIN_VMA, "Ballistic root overlaps the leaf window")
    ASSERT(LEAF_WIN_SIZE % 4 == 0, "LEAF_WIN_SIZE must be a multiple of 4")

    /* In the order of the LEAF_* enum of ballistic.h and LEAVES in build.sh. */
    OVERLAY LEAF_WIN_VMA : NOCROSSREFS {
        .leaf0 { *leaf_menu.o(.text .text.* .rodata .rodata.*) }
        .leaf1 { *leaf_game.o(.text .text.* .rodata .rodata.*) }
        .leaf2 { *leaf_setup.o(.text .text.* .rodata .rodata.*) }
        .leaf3 { *leaf_hist.o(.text .text.* .rodata .rodata.*) }
        .leaf4 { *leaf_turn.o(.text .text.* .rodata .rodata.*) }
        .leaf5 { *leaf_link.o(.text .text.* .rodata .rodata.*) }
        .leaf6 { *leaf_aim.o(.text .text.* .rodata .rodata.*) }
    } > APP

    /DISCARD/ : { *(.ARM.exidx*) *(.ARM.extab*) *(.eh_frame*) *(.comment) *(.note.*) }
}
