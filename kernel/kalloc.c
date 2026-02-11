// Physical memory allocator, for user processes,
// kernel stacks, page-table pages,
// and pipe buffers. Allocates whole 4096-byte pages.

#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"
#include <stddef.h>

void freerange(void *pa_start, void *pa_end);

extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

struct {
  struct spinlock lock;
  struct run *freelist;
} kmem[NCPU];  // 为每个CPU分配一个 

void
kinit()
{
  // 修改1：将 NKMTABLE 改为 NCPU
  for (int i = 0; i < NCPU; i++) {
    char lockname[16];
    // 修改2：使用 xv6 的 snprintf（在 printf.c 中实现）
    // 或者使用简单的字符串构造
    // 修改3：将 kmtable 改为 kmem
    // sprintf(lockname, "kmem%d", i);  // 这会冲突
    // 简单构造 "kmem0", "kmem1" 等
    lockname[0] = 'k';
    lockname[1] = 'm';
    lockname[2] = 'e';
    lockname[3] = 'm';
    if (i < 10) {
      lockname[4] = '0' + i;
      lockname[5] = '\0';
    } else {
      // 简单处理两位数（实际上 NCPU 通常很小）
      lockname[4] = '0' + (i / 10);
      lockname[5] = '0' + (i % 10);
      lockname[6] = '\0';
    }
    
    initlock(&kmem[i].lock, lockname);
    
    // 修改4：修复 freerange 调用 - 不需要传递 freelist 参数
    // freerange 会自己处理初始化
  }
  
  // 初始化所有内存到第一个CPU的freelist
  // 注意：这里简化处理，将所有内存初始分配到一个CPU
  freerange(end, (void *)PHYSTOP);
}
void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  
  // 在 kinit() 阶段，将所有内存初始分配到 CPU 0
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE) {
    struct run *r = (struct run*)p;
    
    acquire(&kmem[0].lock);
    r->next = kmem[0].freelist;
    kmem[0].freelist = r;
    release(&kmem[0].lock);
  }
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
  
  // 填充垃圾值
  memset(pa, 1, PGSIZE);
  
  r = (struct run*)pa;
  
  // 获取当前CPU ID
  push_off();
  int cpu = cpuid();
  pop_off();
  
  acquire(&kmem[cpu].lock);
  r->next = kmem[cpu].freelist;
  kmem[cpu].freelist = r;
  release(&kmem[cpu].lock);
}

// Allocate one 4096-byte page of physical memory.
// Returns a pointer that the kernel can use.
// Returns 0 if the memory cannot be allocated.
void *
kalloc(void)
{
  struct run *r;
  
  push_off();
  int cpu = cpuid();
  pop_off();
  
  // 先尝试从自己的CPU分配
  acquire(&kmem[cpu].lock);
  r = kmem[cpu].freelist;
  if(r) {
    kmem[cpu].freelist = r->next;
    release(&kmem[cpu].lock);
  } else {
    release(&kmem[cpu].lock);
    
    // 从其他CPU窃取一个页面（简化版）
    for(int i = 0; i < NCPU; i++) {
      if(i == cpu) continue;
      
      acquire(&kmem[i].lock);
      r = kmem[i].freelist;
      if(r) {
        kmem[i].freelist = r->next;
        release(&kmem[i].lock);
        
        // 直接返回窃取的页面，不放入自己的链表
        if(r)
          memset((char*)r, 5, PGSIZE);
        return (void*)r;
      }
      release(&kmem[i].lock);
    }
    r = 0;  // 所有CPU都没有空闲内存
  }
  
  if(r)
    memset((char*)r, 5, PGSIZE);
  
  return (void*)r;
}