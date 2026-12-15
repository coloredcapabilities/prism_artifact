/*
 * enclave.ld — Linker script for PRISM enclaves (.so).
 *
 * Packs all sections into a single contiguous RWX LOAD segment so the whole
 * enclave fits within the data capability after cinvoke. .dynsym/.dynstr are
 * kept so symbol tools (and dlsym-based host code) still see the symbols.
 */

PHDRS
{
    enclave PT_LOAD FLAGS(7);  /* RWX */
    dyn     PT_DYNAMIC;
    tls     PT_TLS;
}

SECTIONS
{
    . = SIZEOF_HEADERS;

    .dynsym : { *(.dynsym) } :enclave
    .gnu.hash : { *(.gnu.hash) } :enclave
    .hash : { *(.hash) } :enclave
    .dynstr : { *(.dynstr) } :enclave

    /*
     * Layout within .text segment:
     *   [+0x000 .. +0x800)  Trampoline code (must fit in 2KB!)
     *   [+0x800 .. +0xC00)  SSA (HMM interrupt checkpoint + trampoline state)
     *   [+0xC00 ..)         Rest of code
     *
     * The HMM expects the SSA at fixed offset 0x800 from the data cap base.
     * The data cap base = user_entry_va = runtime VA of tee_entry = .text start.
     * So SSA is at .text_start + 0x800.
     */
    .text ALIGN(0x1000) : {
        __text_start = .;
        *(.text.trampoline)
        . = __text_start + 0x800;           /* SSA at +0x800 from .text start */
        __ssa_base = .;
        . += 0x400;                         /* 1024 bytes: interrupt SSA + OCALL state */
        *(.text .text.*)
    } :enclave
    .rodata : { *(.rodata .rodata.*) } :enclave
    __cap_relocs : {
        PROVIDE(__start___cap_relocs = .);
        *(__cap_relocs)
        PROVIDE(__stop___cap_relocs = .);
    } :enclave
    .captable : { *(.captable .captable.*) } :enclave
    PROVIDE(__globals_start = .);
    .data : { *(.data .data.* .sdata .sdata.*) } :enclave
    .dynamic : { *(.dynamic) } :enclave :dyn
    .tdata : { *(.tdata .tdata.*) } :enclave :tls
    .tbss : { *(.tbss .tbss.*) } :enclave :tls
    .bss : { *(.bss .bss.* .sbss .sbss.* COMMON) } :enclave
    PROVIDE(__globals_end = .);

    /* Heap in its own section, OUTSIDE [__globals_start, __globals_end), so the
     * PVT sweep scans it separately bounded to its used extent (__heap_brk)
     * rather than walking the whole multi-MB buffer as part of globals. */
    .enclave_heap (NOLOAD) : { *(.enclave_heap) } :enclave

    /* Stack: 2MB, grows down from __stack_top */
    . = ALIGN(16);
    .stack (NOLOAD) : {
        __stack_base = .;
        . += 0x200000;
        __stack_top = .;
    } :enclave

    PROVIDE(__enclave_end = .);

    /DISCARD/ : {
        *(.eh_frame_hdr .eh_frame)
        *(.comment)
        *(.riscv.attributes)
        *(.init)
        *(.fini)
        *(.init_array)
        *(.fini_array)
    }
}
