// See LICENSE for license details.

#include <stdint.h>
#include <string.h>
#include <stdarg.h>
#include <stdio.h>
#include <limits.h>
#include <sys/signal.h>
#ifdef FPGA
#include "uart_16550.h"
#endif
#include "util.h"

#ifdef TLSF
#include "tlsf.h"
tlsf_t tlsf;
__attribute__((section(".sealingbitmap")))
char sbitmap[8192];   // fits up to otype<384
#endif
extern volatile uint64_t tohost;
extern volatile uint64_t fromhost;

#if __CHERI__
#include <cheri_init_globals.h>
#include <cheriintrin.h>

void
_start_purecap(void) {
  cheri_init_globals_3(__builtin_cheri_global_data_get(),
      __builtin_cheri_program_counter_get(),
      __builtin_cheri_global_data_get());
}
#endif

int main(int, char **);
int ee_printf(const char *fmt, ...);

__attribute__((optnone))
void _exit(int status) {

  tohost = status;

#ifdef FPGA
  ee_printf("Exit code %d", status);
#endif

  //while (1) {
  //  __asm__ volatile("ebreak");
  //}
}
#ifdef TLSF
int _sbrk() { return -1; }
int _kill(int pid, int sig) { return -1; }
int _getpid() { return -1; }
int _read(int file, char *ptr, int len) { return -1; }
int _lseek(int file, int ptr, int dir) { return -1; }
int _close(int file) { return -1; }
int _write(int file, char *ptr, int len) { return -1; }
int _isatty(int file) { return 0; }
int _fstat(int file, struct stat *st) { return -1; }
#endif

#ifdef TLSF

void *malloc(size_t size);
void *malloc(size_t size)
{
    void *ptr;
#ifdef CHERI
    size_t rounded_len = __builtin_cheri_round_representable_length(size);
#endif

#ifdef CHERI
    ptr = tlsf_malloc(tlsf, rounded_len);
    ptr = __builtin_cheri_bounds_set(ptr, rounded_len);
    //explicit_bzero(ptr, rounded_len);
#else
    ptr = tlsf_malloc(tlsf, size);
#endif

    return ptr;
}


#ifdef CHERI
int otype;
int otypes[] = {1, 64, 129};
int ctr=1;
/* Colored capabilities*/

static void* cc_set_objectid(void* p){
    // otype = otypes[ctr];
    otype = ctr;
    ctr++;
    
    p = __builtin_cheri_cc_set_type(p, otype);
    __asm("fence");
	return p; 
}

void* colored_malloc(size_t size)
{
   void *ptr = tlsf_malloc(tlsf, size); 
   ptr = __builtin_cheri_bounds_set(ptr, size);
   ptr = cc_set_objectid(ptr); 
   return ptr; 
}

void* colored_posix_memalign(size_t align, size_t size)
{
   void *ptr = tlsf_memalign(tlsf, align, size); 
   ptr = __builtin_cheri_bounds_set(ptr, size);
   ptr = cc_set_objectid(ptr); 
   return ptr; 
}
#endif

static unsigned char global_heap[0x80000];

__attribute__((optnone))
void write_sealing_bitmap(int arg_otype, int val){
     int byte = arg_otype/8;
     int bit = arg_otype%8;
     uint8_t mask = (uint8_t)(1U << bit); /* use 1U to avoid signed-shift issues */

     if (val)
         sbitmap[byte] |= mask;
     else
         sbitmap[byte] &= (uint8_t)~mask;
 }

void free(void *ptr);
void free(void *ptr)
{
    ptr = __builtin_cheri_address_set(tlsf, __builtin_cheri_address_get(ptr));
    ptr =  __builtin_cheri_cc_set_type(ptr, -1);
    tlsf_free(tlsf, ptr);
    write_sealing_bitmap(otype, 1);
}

/* it will run before the main() function*/
/* static uint8_t __attribute__((aligned(0x1000))) app_heap_address[200000]; 
*/
__attribute__((optnone))
int libtlsf_init()
{
    size_t  app_heap_size = 0x4000; 
    size_t uxAddress;
    uintptr_t app_heap_address = (uintptr_t)global_heap;
    tlsf = tlsf_create_with_pool((void *)app_heap_address, app_heap_size);
   return 1;        
}
#endif 

void handle_trap(unsigned long mcause, unsigned long mepc) {

#ifdef FPGA
  ee_printf("Unexpected trap %lu @pc=0x%lx\n", mcause, mepc);
#endif
#ifdef REPORT_TRAP_CAUSE
  /* debug builds (XCFLAGS=-DREPORT_TRAP_CAUSE): expose the cause in tohost
   * as 0x100 | mcause instead of the opaque -1 */
  tohost = 0x100 | (mcause & 0xff);
  while (1);
#endif
  _exit(-1);
}

void cc_write(long val){
  __asm __volatile("csrw ccp, %0" :: "r" (val));
}

__attribute__((optnone))
void _init(int cid, int nc)
{
#ifdef FPGA
  uart0_init(); 
#endif 
  cc_write(0x80040000);

#ifdef TLSF
  libtlsf_init(); 
#endif
  // only single-threaded programs should ever get here.
  int ret = main(0, 0);

  _exit(ret);
}
