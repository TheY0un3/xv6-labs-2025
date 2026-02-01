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
#define DEBUG_COW 1
extern char end[]; // first address after kernel.
                   // defined by kernel.ld.

struct run {
  struct run *next;
};

struct {
  struct spinlock lock;
  struct run *freelist;
} kmem;

// 引用计数数组 - COW核心数据结构
// 每个物理页对应一个引用计数
uint8 refcnt[PHYSTOP / PGSIZE];

void
kinit()
{
  initlock(&kmem.lock, "kmem");
  
  // 初始化所有引用计数为0
  for(int i = 0; i < PHYSTOP / PGSIZE; i++) {
    refcnt[i] = 0;
  }
  
  freerange(end, (void*)PHYSTOP);
}

void
freerange(void *pa_start, void *pa_end)
{
  char *p;
  p = (char*)PGROUNDUP((uint64)pa_start);
  
  printf("freerange: from 0x%p to 0x%p\n", pa_start, pa_end);
  
  for(; p + PGSIZE <= (char*)pa_end; p += PGSIZE) {
    int idx = (uint64)p / PGSIZE;
    
    // 【关键】检查并修复任何非零的引用计数
    if(refcnt[idx] != 0) {
      printf("freerange WARNING: page 0x%p idx=%d has refcnt=%d, fixing to 0\n",
             p, idx, refcnt[idx]);
      refcnt[idx] = 0;
    }
    
    // 直接添加到空闲链表
    struct run *r = (struct run*)p;
    acquire(&kmem.lock);
    r->next = kmem.freelist;
    kmem.freelist = r;
    release(&kmem.lock);
  }
  printf("freerange: done\n");
}

// 增加物理页的引用计数
void
krefinc(void *pa)
{
  acquire(&kmem.lock);
  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("krefinc");
  
  int idx = (uint64)pa / PGSIZE;
  
  if(refcnt[idx] == 0) {
    // 【关键修复】引用计数为0时设为1是正常的（第一次被引用）
    refcnt[idx] = 1;
  } else {
    refcnt[idx]++;
  }
  
  release(&kmem.lock);
}

// 减少物理页的引用计数，如果减到0则释放
void
decref_and_maybe_free(void *pa)
{
  struct run *r;
  int idx = (uint64)pa / PGSIZE;
  int should_free = 0;
  
  acquire(&kmem.lock);
  
  if(refcnt[idx] > 0) {
    refcnt[idx]--;
    
    if(refcnt[idx] == 0) {
      should_free = 1;
      refcnt[idx] = 0;
    }
  }
  
  release(&kmem.lock);
  
  if(should_free) {
    // 真正释放页面
    memset(pa, 1, PGSIZE);
    
    acquire(&kmem.lock);
    r = (struct run*)pa;
    r->next = kmem.freelist;
    kmem.freelist = r;
    release(&kmem.lock);
  }
}
// 获取物理页的引用计数
int
krefcount(void *pa)
{
  acquire(&kmem.lock);
  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("krefcount");
  
  int idx = (uint64)pa / PGSIZE;
  int cnt = refcnt[idx];
  release(&kmem.lock);
  return cnt;
}

// Free the page of physical memory pointed at by pa
void
kfree(void *pa)
{
  struct run *r;

  if(((uint64)pa % PGSIZE) != 0 || (char*)pa < end || (uint64)pa >= PHYSTOP)
    panic("kfree");

  // 对于内核页面，直接释放
  memset(pa, 1, PGSIZE);
  
  r = (struct run*)pa;
  acquire(&kmem.lock);
  
  // 简单防止重复添加
  struct run *check;
  for(check = kmem.freelist; check; check = check->next) {
    if(check == r) {
      // 已经在链表中
      release(&kmem.lock);
      return;
    }
  }
  
  r->next = kmem.freelist;
  kmem.freelist = r;
  
  release(&kmem.lock);
}

// Allocate one 4096-byte page
void *
kalloc(void)
{
  struct run *r;

  acquire(&kmem.lock);
  r = kmem.freelist;
  if(r) {
    kmem.freelist = r->next;
    int idx = (uint64)r / PGSIZE;
    
    // 新分配的页面引用计数设为1
    refcnt[idx] = 1;
  }
  release(&kmem.lock);

  if(r) {
    memset((char*)r, 5, PGSIZE);
  }
  return (void*)r;
}

// 【新增】显示内存状态函数
void
show_memory_status(void)
{
  acquire(&kmem.lock);
  
  // 统计空闲页面
  int free_count = 0;
  struct run *r;
  for(r = kmem.freelist; r; r = r->next) {
    free_count++;
  }
  
  // 统计引用计数>0的页面
  int used_count = 0;
  int multi_ref_count = 0;
  for(int i = 0; i < PHYSTOP / PGSIZE; i++) {
    if(refcnt[i] > 0) {
      used_count++;
      if(refcnt[i] > 1) {
        multi_ref_count++;
      }
    }
  }
  
  printf("Memory: free=%d used=%d (multi_ref=%d) total=%ld\n", 
         free_count, used_count, multi_ref_count, PHYSTOP / PGSIZE);
  
  release(&kmem.lock);
}