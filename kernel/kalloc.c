// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

struct {
  struct spinlock lock;
  struct run *freelist;
} kmem;

struct spinlock kmem_ref_lock;       // 保护引用计数数组的锁
int page_ref[PHYSTOP / PGSIZE];      // 物理页引用计数数组

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  initlock(&kmem_ref_lock, "kmem_ref");
  freerange(end, (void*)PHYSTOP);
}


// 增加物理页引用计数
void
inc_ref(void* pa)
{
  if ((uint64)pa < (uint64)end || (uint64)pa >= PHYSTOP)
    return; // 过滤非法物理地址
  acquire(&kmem_ref_lock);
  page_ref[(uint64)pa / PGSIZE]++;
  release(&kmem_ref_lock);
}

// 获取物理页引用计数
int
get_ref(void* pa)
{
  if ((uint64)pa < (uint64)end || (uint64)pa >= PHYSTOP)
    return 0; // 过滤非法物理地址
  acquire(&kmem_ref_lock);
  int count = page_ref[(uint64)pa / PGSIZE];
  release(&kmem_ref_lock);
  return count;
}



void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE)
    kfree(p);
}

// Free the page of physical memory pointed at by pa,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void *pa)
{
  struct run *r;

  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  acquire(&kmem_ref_lock);
  if (page_ref[(uint64)pa / PGSIZE] > 1) {
    page_ref[(uint64)pa / PGSIZE]--;
    release(&kmem_ref_lock);
    return; // 还有其他进程在使用，不真正释放
  }
  page_ref[(uint64)pa / PGSIZE] = 0;
  release(&kmem_ref_lock);

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run*)pa;

  acquire(&kmem.lock);
  r->next = kmem.freelist;
  kmem.freelist = r;
  release(&kmem.lock);
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kalloc(void)
{
  struct run *r;

  acquire(&kmem.lock);
  r = kmem.freelist;
  if(r)
    kmem.freelist = r->next;
  release(&kmem.lock);

  if (r) {
    memset((char*)r, 5, PGSIZE);
    acquire(&kmem_ref_lock);
    page_ref[(uint64)r / PGSIZE] = 1; // 初始引用计数为 1
    release(&kmem_ref_lock);
  }
  return (void*)r;
}
