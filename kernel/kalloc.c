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

// 物理页引用计数
// PHYSTOP = 0x88000000, end 大约 0x80000000, 最大页数约 0x8000000/PGSIZE = 32768
#define MAX_PHY_PAGES 32768

struct {
  struct spinlock lock;
  int count[MAX_PHY_PAGES];
} pageref;

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  initlock(&pageref.lock, "pageref");
  
  // 初始化引用计数数组
  for(int i = 0; i < MAX_PHY_PAGES; i++) {
    pageref.count[i] = 0;
  }
  
  freerange(end, (void*)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE)
    kfree(p);
}

// 获取物理页的引用计数
int
get_page_ref(void *pa)
{
  uint64 id = ((uint64)pa - (uint64)end) / PGSIZE;
  if(id >= MAX_PHY_PAGES) {
    return 0;
  }
  return pageref.count[id];
}

// 增加物理页的引用计数
void
kref(void *pa)
{
  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kref");
  
  uint64 id = ((uint64)pa - (uint64)end) / PGSIZE;
  if(id >= MAX_PHY_PAGES) {
    panic("kref: invalid pa");
  }
  
  acquire(&pageref.lock);
  pageref.count[id]++;
  release(&pageref.lock);
}

// 减少物理页的引用计数，当计数为0时释放页面
void
kdecref(void *pa)
{
  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kdecref");
  
  uint64 id = ((uint64)pa - (uint64)end) / PGSIZE;
  if(id >= MAX_PHY_PAGES) {
    panic("kdecref: invalid pa");
  }
  
  acquire(&pageref.lock);
  if(pageref.count[id] < 1) {
    panic("kdecref: refcount underflow");
  }
  pageref.count[id]--;
  int cnt = pageref.count[id];
  release(&pageref.lock);
  
  if(cnt == 0) {
    // 引用计数为0，释放页面
    kfree(pa);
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

  if(r) {
    memset((char*)r, 5, PGSIZE); // fill with junk
    // 新分配的页面，引用计数设为1
    uint64 id = ((uint64)r - (uint64)end) / PGSIZE;
    if(id < MAX_PHY_PAGES) {
      acquire(&pageref.lock);
      pageref.count[id] = 1;
      release(&pageref.lock);
    }
  }
  return (void*)r;
}

// 为兼容性，保留旧接口，调用新接口
void
kref_pa(uint64 pa)
{
  kref((void*)pa);
}

void
kdecref_pa(uint64 pa)
{
  kdecref((void*)pa);
}