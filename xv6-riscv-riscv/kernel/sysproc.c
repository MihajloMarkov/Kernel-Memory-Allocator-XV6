#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "proc.h"
#include "vm.h"
#include "slab.h"

extern pagetable_t kernel_pagetable;

uint64
sys_exit(void)
{
  int n;
  argint(0, &n);
  kexit(n);
  return 0;  // not reached
}

uint64
sys_getpid(void)
{
  return myproc()->pid;
}

uint64
sys_fork(void)
{
  return kfork();
}

uint64
sys_wait(void)
{
  uint64 p;
  argaddr(0, &p);
  return kwait(p);
}

uint64
sys_sbrk(void)
{
  uint64 addr;
  int t;
  int n;

  argint(0, &n);
  argint(1, &t);
  addr = myproc()->sz;

  if(t == SBRK_EAGER || n < 0) {
    if(growproc(n) < 0) {
      return -1;
    }
  } else {
    // Lazily allocate memory for this process: increase its memory
    // size but don't allocate memory. If the processes uses the
    // memory, vmfault() will allocate it.
    if(addr + n < addr)
      return -1;
    if(addr + n > TRAPFRAME)
      return -1;
    myproc()->sz += n;
  }
  return addr;
}

uint64
sys_pause(void)
{
  int n;
  uint ticks0;

  argint(0, &n);
  if(n < 0)
    n = 0;
  acquire(&tickslock);
  ticks0 = ticks;
  while(ticks - ticks0 < n){
    if(killed(myproc())){
      release(&tickslock);
      return -1;
    }
    sleep(&ticks, &tickslock);
  }
  release(&tickslock);
  return 0;
}

uint64
sys_kill(void)
{
  int pid;

  argint(0, &pid);
  return kkill(pid);
}

// return how many clock tick interrupts have occurred
// since start.
uint64
sys_uptime(void)
{
  uint xticks;

  acquire(&tickslock);
  xticks = ticks;
  release(&tickslock);
  return xticks;
}

// wrap kmem_init for user space
uint64  sys_kmem_init(void)
{
  uint64 user_space;
  int block_num;
  pte_t* pte;
  uint64 pa;
  uint flags;

  argaddr(0, &user_space);
  argint(1, &block_num);

  if (block_num <= 0) {
    return -1;
  }

  if (user_space % BLOCK_SIZE != 0) {
    user_space = (uint64)(user_space / BLOCK_SIZE * BLOCK_SIZE + BLOCK_SIZE);
  }

  struct proc* old = myproc();
  for(int i = 0; i < old->sz; i += PGSIZE){
    if((pte = walk(old->pagetable, i, 0)) == 0)
      continue;   // page table entry hasn't been allocated
    if((*pte & PTE_V) == 0)
      continue;   // physical page hasn't been allocated
    pa = PTE2PA(*pte);
    flags = PTE_FLAGS(*pte) & ~PTE_U;

    if(mappages(kernel_pagetable, i , PGSIZE, (uint64)pa, flags) != 0){
      goto err;
    }
  }


  kmem_init((void *)user_space, block_num);
  return 0;

  err:
    return -1;
}


uint64 sys_kmem_cache_create(void) {
  uint64 name;
  int sz;
  //char kname[128]; // 128 is the hardcoded limit

  uint64 ctor;
  uint64 dtor;

  argaddr(0, &name);

  argint(1, &sz);

  argaddr(2, &ctor);

  argaddr(3, &dtor);

  printf("Size = %d; Ctor = %p; Dtor = %p; Name = %p\n",sz, (void*)ctor, (void*)dtor, (void*)name);

  if (sz <= 0) {
    return -1;
  }

  void* cache = kmem_cache_create((char*)name, sz,  (void (*)(void*))ctor,  (void (*)(void*))dtor);
  return (uint64)cache;
}


uint64 sys_kmem_cache_shrink(void)
{
  uint64 ucache;
  kmem_cache_t* cache;

  argaddr(0, &ucache);

  cache = (kmem_cache_t *)ucache;

  int freed = kmem_cache_shrink(cache);

  if (freed < 0)
    return -1;

  return freed;
}

uint64 sys_kmem_cache_alloc(void)
{
  uint64 ucache;
  kmem_cache_t *cache;
  void *obj;

  argaddr(0, &ucache);
  cache = (kmem_cache_t *)ucache;

  obj = kmem_cache_alloc(cache);
  if (!obj)
    return 0;

  return (uint64)obj;
}

uint64 sys_kmem_cache_free(void)
{
  uint64 ucache;
  uint64 uobj;

  argaddr(0, &ucache);
  argaddr(1, &uobj);

  kmem_cache_free((kmem_cache_t *)ucache, (void *)uobj);
  return 0;
}


uint64 sys_kmem_cache_destroy(void)
{
  uint64 ucache;

  argaddr(0, &ucache);

  kmem_cache_destroy((kmem_cache_t *)ucache);
  return 0;
}


uint64 sys_kmalloc(void)
{
  int size;
  void *p;

  argint(0, &size);
  if (size <= 0)
    return 0;

  p = slab_kmalloc(size);
  return (uint64)p;
}

uint64 sys_kfree(void)
{
  uint64 uptr;

  argaddr(0, &uptr);
  slab_kfree((void *)uptr);
  return 0;
}

uint64 sys_kmem_cache_info(void)
{
  uint64 ucache;

  argaddr(0, &ucache);

  kmem_cache_info((kmem_cache_t *)ucache);
  return 0;
}

uint64 sys_kmem_cache_error(void)
{
  uint64 ucache;
  int ret;

  argaddr(0, &ucache);

  ret = kmem_cache_error((kmem_cache_t *)ucache);
  return ret;
}


uint64 sys_slab_kmalloc(void)
{
  int size;
  void *p;

  argint(0, &size);

  if (size <= 0)
    return 0;

  p = slab_kmalloc(size);
  if (!p)
    return 0;

  return (uint64)p;
}


uint64 sys_slab_kfree(void)
{
  uint64 uptr;

  argaddr(0, &uptr);

  slab_kfree((void *)uptr);
  return 0;
}