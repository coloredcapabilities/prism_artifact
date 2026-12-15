/*======================================================================*/
/* Proxy kernel linker script                                           */
/*======================================================================*/
/* This is the linker script used when building the proxy kernel. */

/*----------------------------------------------------------------------*/
/* Setup                                                                */
/*----------------------------------------------------------------------*/

/* The OUTPUT_ARCH command specifies the machine architecture where the
   argument is one of the names used in the BFD library. More
   specifically one of the entires in bfd/cpu-mips.c */

OUTPUT_ARCH( "riscv" )
ENTRY(_start)

/*----------------------------------------------------------------------*/
/* Sections                                                             */
/*----------------------------------------------------------------------*/

SECTIONS
{

  /* text: test code section */
  . = 0x80000000;
  .text.init : { *(.text.init) }
  
  . = ALIGN(0x1000);
  .tohost : { *(.tohost) }

  .text : { *(.text) }

  /* TEE enclave code: isolated at a separate PA far from main code */
  . = 0x80100000;
  .tee_enclave : ALIGN(0x2000) { *(.tee_enclave) }

  /* data segment */
  . = 0x80200000;
  .data : { *(.data) }

  . = 0x80040000;
  .sealingbitmap : ALIGN(0x1000) {
    *(.sealingbitmap)
  }


  __cap_relocs : {
     . = ALIGN(8);
     *(.cap_reloc)
  }

  .captable : {
     . = ALIGN(8);
  }

  /* thread-local data segment */
  .tdata :
  {
    . = ALIGN(8);
    _tls_data = .;
    *(.tdata.begin)
    *(.tdata)
    *(.tdata.end)
  }

  .sdata : {
    __global_pointer$ = . + 0x800;
    *(.srodata.cst16) *(.srodata.cst8) *(.srodata.cst4) *(.srodata.cst2) *(.srodata*)
    *(.sdata .sdata.* .gnu.linkonce.s.*)
  }

  /* bss segment */
  .sbss : {
    *(.sbss .sbss.* .gnu.linkonce.sb.*)
    *(.scommon)
  }
  .bss : { *(.bss) }
  .tbss :
  {
    *(.tbss)
    *(.tbss.end)
    _end = .;
  }

  /* End of uninitalized data segement */
}

