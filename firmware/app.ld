/* SPDX-License-Identifier: GPL-3.0-only
 * Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments */
/* FELUCCA memory map.
 * Code + constants execute in place from XIP (app.bin offset 0 = 0x02000120).
 * 0x01C00000..0x01C07F00 holds .ram_text (code that must run while the flash is busy: the flash driver) and after it
 * .lowram (#273: SRAM Felucca kept for a RAM-run debug build we do not have, 0x01C06000..0x01C08000, plus what
 * .ram_text leaves of its 24 KiB; as sloop-fm1 did). crt0.S writes the SPL's state at 0x01C07F20: the region stops at
 * 0x01C07F00. main.c proves .lowram word by word and zeroes it at boot (lowram_prove), tools/build.py reports it.
 * RAM  : .bss/.data (24 KiB plus 384 B): what the audio and key-scan interrupts touch, small variables
 * POOL : big zero-initialised buffers (FX lines, canvases, the parts' engine memory, the main loop's work
 *        buffers), section .pool. The same SRAM: the RAM / POOL boundary only splits the budget (1.5: 96 / 336
 *        KiB -> 24 / 408 KiB: the four voices' state and buffers live in the pool; 1.27: 128 B more to the pool, which
 *        the effects' module table left .bss for, engine.c node_t fxrun; 1.33: 4 KiB of the main stack, as free pool,
 *        #1450 / #1452, D-373; 1.37: 512 B more of the main stack, to RAM, for FM-1 Live's state, #1716; 1 KiB more of
 *        it for FM-1 LINK's state, #595, D-1375; 1 KiB of the supervisor stack, as free pool, #1904, D-373's
 *        amendment); tools/build.py reads both lengths from here
 * STACKS with 256-byte guard bands; NOINIT survives resets and UBOOT entry. Main stack 10,496 B, supervisor stack 6,912 B
 *        (it held at most 3,244 B on the test FM-1 and in the emulator; 1 KiB to the pool in #1904);
 *        both painted at boot and their deepest use reported (#273: main.c stack_paint, DIAG page 124). Below the guard band
 *        under the main stack, 4 KiB for the second core (#271, hal/fm1_cpu1.h): its user stack (3,584 B; it guards its
 *        own lowest 256 B) and its supervisor stack (512 B, exceptions only). The main stack gave them up (D-379), 4 KiB
 *        more to the pool after the stack diet (D-373: it held at most 6,100 B on the test FM-1; tools/build.py keeps it
 *        1.5x the deepest call chain, D-1124), 512 B to RAM in 1.37 (D-373's amendment), 4 KiB more to the pool in
 *        1.38 for Bluetooth's state (D-1375), and 1 KiB more for FM-1 LINK's (#595, D-1375): 10,496 B.
 * .c1_text, right after .ram_text: the second core's waiting loop (hal/fm1_cpu1.h fm1_c1_main), in RAM so that an idle
 *        core 1 never fetches from the flash; the PC limit for RAM code covers both (_rt_start.._c1_end, fm1_guard.h).
 * 0x01C7FD50.. is reserved: boot_info, boot-state mailbox, vector table. */
MEMORY
{
    XIP    (rx)  : ORIGIN = 0x02000120, LENGTH = 0x8DFBC
    RAMTEXT (rwx): ORIGIN = 0x01C00000, LENGTH = 0x7F00
    RAM    (rwx) : ORIGIN = 0x01C08000, LENGTH = 0x6180
    POOL   (rw)  : ORIGIN = 0x01C0E180, LENGTH = 0x68880
    NOINIT (rwx) : ORIGIN = 0x01C7C000, LENGTH = 0x3D50
}
SECTIONS
{
    /* Only .text runs in place. build.py appends the other four initialized sections packed at _etext, checks the
     * resulting app against the same XIP slot and proves the boot decoder restores exactly the linked bytes. */
    _app_start = ORIGIN(XIP);
    _app_limit = ORIGIN(XIP) + LENGTH(XIP);
    /* .text.near: the code that calls to or from .fast_text (tools/size_fns.py near_fast), first, within a call's reach of
     * it (4 MiB) */
    .text : { KEEP(*(.text.crt0)) *(.text.near.*) _near_end = .; *(.text*) *(.rodata*) . = ALIGN(4); _etext = .; } > XIP
    .ram_text : { _rt_start = .; KEEP(*(.ram_text*)) . = ALIGN(4); _rt_end = .; } > RAMTEXT
    .c1_text : { . = ALIGN(4); _c1_start = .; KEEP(*(.c1_text*)) . = ALIGN(4); _c1_end = .; } > RAMTEXT
    .lowram (NOLOAD) : { . = ALIGN(4); _lr_start = .; *(.lowram*) . = ALIGN(4); _lr_end = .; } > RAMTEXT
    _lr_limit = ORIGIN(RAMTEXT) + LENGTH(RAMTEXT);
    /* .bss first, at RAM's start (its 64-byte aligned core-1 mailbox, fm1_cpu1.h, then needs no padding before it), then
     * .data; in each the most aligned variables first, so that fewer gaps are left between them (#1975) */
    .bss (NOLOAD) : { _bss_start = .; *(SORT_BY_ALIGNMENT(.bss*)) *(SORT_BY_ALIGNMENT(.sbss*)) *(COMMON) . = ALIGN(4);
                      _bss_end = .; } > RAM
    .data : { . = ALIGN(4); _data_start = .; *(SORT_BY_ALIGNMENT(.data*)) *(SORT_BY_ALIGNMENT(.sdata*)) . = ALIGN(4);
              _data_end = .; } > RAM
    .pool (NOLOAD) : { _pool_start = .; *(.pool*) . = ALIGN(4); _pool_end = .; } > POOL
    .noinit (NOLOAD) : { *(.noinit*) } > NOINIT
    /* hot engine code (tools/build.py FAST_TEXT) in the rest of NOINIT, copied from its load address at every boot
     * (main.c fm1_cstart), so what the boot ROM leaves there does not matter. Within a call's reach (+-4 MiB) of the
     * code in XIP; the RAM below 0x01C80000 - 4 MiB is not. The section itself is word aligned (ALIGN(4) after the
     * colon), so _ft_start is its first byte: .noinit can end on any byte (tools/build.py checks). */
    .fast_text : ALIGN(4) { _ft_start = .; KEEP(*(.fast_text*)) . = ALIGN(4); _ft_end = .; } > NOINIT
    _ram_bytes = SIZEOF(.ram_text) + SIZEOF(.c1_text) + SIZEOF(.data) + SIZEOF(.fast_text);
    _c1_ustack = 0x01C76A00; _c1_ustack_top = 0x01C77800; _c1_sstack_top = 0x01C77A00;
    _guard0 = 0x01C77A00; _ustack_lo = 0x01C77B00; _ustack_top = 0x01C7A400;
    _guard1 = 0x01C7A400; _sstack_lo = 0x01C7A500; _sstack_top = 0x01C7C000;
    /DISCARD/ : { *(.comment) *(.note*) }
}
