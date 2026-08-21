// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"

void freerange(void* pa_start, void* pa_end);

extern char end[]; // first address after kernel.
// defined by kernel.ld.

struct run {
  struct run* next;
};

// 将单一锁与链表替换为按 CPU 划分的数组 (per-CPU freelists)
struct {
  struct spinlock lock;
  struct run* freelist;
} kmem[NCPU];

void
kinit()
{
  char lockname[16];
  // 为每个 CPU 独立初始化锁，锁名必须以 "kmem" 开头
  for (int i = 0; i < NCPU; i++) {
    snprintf(lockname, sizeof(lockname), "kmem_%d", i);
    initlock(&kmem[i].lock, lockname);
  }
  freerange(end, (void*)PHYSTOP);
}

void
freerange(void* pa_start, void* pa_end)
{
  char* p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for (; p + PGSIZE <= (char*)pa_end; p += PGSIZE)
    kfree(p);
}

// Free the page of physical memory pointed at by pa,
// which normally should have been returned by a
// call to kalloc().  (The exception is when
// initializing the allocator; see kinit above.)
void
kfree(void* pa)
{
  struct run* r;

  if (((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // Fill with junk to catch dangling refs.
  memset(pa, 1, PGSIZE);

  r = (struct run*)pa;

  // 使用 push_off/pop_off 关中断，确保安全获取当前 CPU ID
  push_off();
  int id = cpuid();
  pop_off();

  // 释放的页优先放回当前 CPU 的空闲链表
  acquire(&kmem[id].lock);
  r->next = kmem[id].freelist;
  kmem[id].freelist = r;
  release(&kmem[id].lock);
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void*
kalloc(void)
{
  struct run* r;

  push_off();
  int id = cpuid();
  pop_off();

  // 1. 尝试从当前 CPU 的 freelist 分配内存
  acquire(&kmem[id].lock);
  r = kmem[id].freelist;
  if (r) {
    kmem[id].freelist = r->next;
    release(&kmem[id].lock);
  }
  else {
    // 2. 当前 CPU 链表为空，释放自己的锁，尝试窃取 (steal) 其他 CPU 的内存页
    release(&kmem[id].lock);

    for (int i = 0; i < NCPU; i++) {
      if (i == id) continue;

      acquire(&kmem[i].lock);
      if (kmem[i].freelist) {
        r = kmem[i].freelist;
        kmem[i].freelist = r->next;
        release(&kmem[i].lock);
        break; // 成功窃取一页后立即退出循环
      }
      release(&kmem[i].lock);
    }
  }

  if (r)
    memset((char*)r, 5, PGSIZE); // fill with junk
  return (void*)r;
}
