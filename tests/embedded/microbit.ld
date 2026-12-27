/* Memory layout for the QEMU "microbit" machine: a Cortex-M0 with the memory of
 * an nRF51822. See mps2-an385.ld for what picolibc.ld does with these symbols.
 */

__flash      = 0x00000000;
__flash_size = 0x00040000; /* 256 KiB */
__ram        = 0x20000000;
__ram_size   = 0x00004000; /* 16 KiB */
__stack_size = 0x00001000; /* 4 KiB */

INCLUDE picolibc.ld
