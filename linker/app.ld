/* XDM1241 application linker script.
 * Derived from PlatformIO's GD32F303CC_DEFAULT.ld; only the memory map differs. */

/* Entry Point */
ENTRY(Reset_Handler)

/* Highest address of the user mode stack */ 
_estack = 0x2000c000;    /* end of RAM */
/* Generate a link error if heap and stack don't fit into RAM */
_Min_Heap_Size = 0x200;      /* required amount of heap  */
_Min_Stack_Size = 0x400;     /* required amount of stack */

/* Specify the memory areas */
MEMORY
{
    RAM (xrw)      : ORIGIN = 0x20000000, LENGTH = 48K
    CCRAM (xrw)    : ORIGIN = 0x10000000, LENGTH = 0K
    /* The application slot behind OWON's bootloader: 18 of its 10,240-byte
     * packs (184,320 bytes, to 0x0802F800). A 19th would end past our data
     * log at 0x08030000, which the installers refuse (scripts/serial-update.py,
     * the Link's mupd); the image is sent in whole packs, 0xFF-padded. */
    FLASH (rx)     : ORIGIN = 0x08002800, LENGTH = 18 * 10240
}

/* Flash map (docs/boot.md):
 *   0x08000000-0x080027FF  OWON bootloader - kept; it initialises the panel
 *   0x08002800-0x0802F7FF  this application (18 packs, 180 KB)
 *   0x08030000-0x0803B7FF  our data log, 23 pages (lib/datalog)
 *   0x0803B800-0x0803C7FF  our settings (lib/store)
 *   0x0803C800-0x0803CFFF  saved readings (lib/savelist)
 *   0x0803D000-0x0803D7FF  OWON's bootloader state page: never ours
 *   0x0803D800-0x0803FFFF  stock log / prefs / factory calibration - NEVER erased
 * An image that grows past 0x08030000 fails to link. */
_app_start   = ORIGIN(FLASH);
_app_end_max = ORIGIN(FLASH) + LENGTH(FLASH);
_log_start   = 0x08030000;
_store_start = 0x0803B800;
_store_end   = 0x0803D800;

/* Define output sections */
SECTIONS
{
  /* The startup code goes first into FLASH */
  .isr_vector :
  {
    . = ALIGN(4);
    KEEP(*(.isr_vector)) /* Startup code */
    . = ALIGN(4);
  } >FLASH

  /* The program code and other data goes into FLASH */
  .text :
  {
    . = ALIGN(4);
    *(.text)           /* .text sections (code) */
    *(.text*)          /* .text* sections (code) */
    *(.glue_7)         /* glue arm to thumb code */
    *(.glue_7t)        /* glue thumb to arm code */
    *(.eh_frame)

    KEEP (*(.init))
    KEEP (*(.fini))

    . = ALIGN(4);
    _etext = .;        /* define a global symbols at end of code */
  } >FLASH

  /* Constant data goes into FLASH */
  .rodata :
  {
    . = ALIGN(4);
    *(.rodata)         /* .rodata sections (constants, strings, etc.) */
    *(.rodata*)        /* .rodata* sections (constants, strings, etc.) */
    . = ALIGN(4);
  } >FLASH

  .ARM.extab   : { *(.ARM.extab* .gnu.linkonce.armextab.*) } >FLASH
  .ARM : {
    __exidx_start = .;
    *(.ARM.exidx*)
    __exidx_end = .;
  } >FLASH

  .preinit_array     :
  {
    PROVIDE_HIDDEN (__preinit_array_start = .);
    KEEP (*(.preinit_array*))
    PROVIDE_HIDDEN (__preinit_array_end = .);
  } >FLASH
  .init_array :
  {
    PROVIDE_HIDDEN (__init_array_start = .);
    KEEP (*(SORT(.init_array.*)))
    KEEP (*(.init_array*))
    PROVIDE_HIDDEN (__init_array_end = .);
  } >FLASH
  .fini_array :
  {
    PROVIDE_HIDDEN (__fini_array_start = .);
    KEEP (*(SORT(.fini_array.*)))
    KEEP (*(.fini_array*))
    PROVIDE_HIDDEN (__fini_array_end = .);
  } >FLASH

  /* used by the startup to initialize data */
  _sidata = LOADADDR(.data);

  /* Initialized data sections goes into RAM, load LMA copy after code */
  .data : 
  {
    . = ALIGN(4);
    _sdata = .;        /* create a global symbol at data start */
    *(.data)           /* .data sections */
    *(.data*)          /* .data* sections */

    . = ALIGN(4);
    _edata = .;        /* define a global symbol at data end */
  } >RAM AT> FLASH
  
  /* Uninitialized data section */
  . = ALIGN(4);
  .bss :
  {
    /* This is used by the startup in order to initialize the .bss secion */
    _sbss = .;         /* define a global symbol at bss start */
    __bss_start__ = _sbss;
    *(.bss)
    *(.bss*)
    *(COMMON)

    . = ALIGN(4);
    _ebss = .;         /* define a global symbol at bss end */
    __bss_end__ = _ebss;
  } >RAM

  /* User_heap_stack section, used to check that there is enough RAM left */
  ._user_heap_stack :
  {
    . = ALIGN(4);
    PROVIDE ( end = . );
    PROVIDE ( _end = . );
    . = . + _Min_Heap_Size;
    . = . + _Min_Stack_Size;
    . = ALIGN(4);
  } >RAM

  /* uninitialized CCRAM objects (like, buffers) */
  .ccram_bss :
  {
    __ccram_start_bss__ = .; /* define a global symbol at ccram start */
    KEEP(*(.ccram_bss))
    KEEP(*(.ccram_bss*))
    . = ALIGN(4);
    __ccram_end_bss__ = .; /* define a global symbol at end of *used* CCRAM (BSS) */
  } >CCRAM

  /* initialized CCRAM objects (like, initialized variables) */
  _si_ccram_data = LOADADDR(.ccram_data);
  .ccram_data :
  {
    . = ALIGN(4);
    _ccram_start_data = .;    /* create a global symbol at data start */
    *(.ccram_bss)             /* .data sections */
    *(.ccram_bss*)            /* .data* sections */

    . = ALIGN(4);
    _ccram_end_data = .;      /* define a global symbol at data end */
  } >CCRAM AT> FLASH
  

  /* Remove information from the standard libraries */
  /DISCARD/ :
  {
    libc.a ( * )
    libm.a ( * )
    libgcc.a ( * )
  }

  .ARM.attributes 0 : { *(.ARM.attributes) }
}


