#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "defs.h"
#include "slab.h"

volatile static int started = 0;
void pipeinit();
void cpudatainit();
// start() jumps here in supervisor mode on all CPUs.
void
main()
{
  if(cpuid() == 0){
	kinit();         // physical page allocator
#if MY_ALLOCATOR
    extern char end[];
	uint64 kspace = (uint64)end;
	if (kspace % BLOCK_SIZE != 0)
	{
		kspace = ((kspace >> 12) << 12) + BLOCK_SIZE;
	}
    kmem_init((void*)kspace, 8192/*1<<27*/);  // u test main u se opet radi kmem init PROBLEM
	cpudatainit();
    pipeinit();
#endif
    consoleinit();
    printfinit();
    printf("\n");
    printf("xv6 kernel is booting\n");
    printf("\n");
    kvminit();       // create kernel page table
    kvminithart();   // turn on paging
    procinit();      // process table
    trapinit();      // trap vectors
    trapinithart();  // install kernel trap vector
    plicinit();      // set up interrupt controller
    plicinithart();  // ask PLIC for device interrupts
    binit();         // buffer cache
    iinit();         // inode table
    fileinit();      // file table
    virtio_disk_init(); // emulated hard disk
    userinit();      // first user process
    __sync_synchronize();
    started = 1;
  } else {
    while(started == 0)
      ;
    __sync_synchronize();
    printf("hart %d starting\n", cpuid());
    kvminithart();    // turn on paging
    trapinithart();   // install kernel trap vector
    plicinithart();   // ask PLIC for device interrupts
  }

  scheduler();
}
