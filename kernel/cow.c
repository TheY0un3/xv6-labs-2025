// kernel/cow.c
#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "spinlock.h"
#include "riscv.h"
#include "defs.h"
#include "proc.h"

// 声明walk函数
pte_t* walk(pagetable_t pagetable, uint64 va, int alloc);

// 处理COW缺页异常
int
cowfault(uint64 va, pagetable_t pagetable)
{
  pte_t *pte = walk(pagetable, va, 0);
  if(pte == 0)
    return -1;
  
  if(!(*pte & PTE_V) || !(*pte & PTE_U) || !(*pte & PTE_COW))
    return -1;
  
  uint64 pa = PTE2PA(*pte);
  
  // 分配新页面
  char *mem = kalloc();
  if(mem == 0)
    return -1;
  
  // 复制内容
  memmove(mem, (char*)pa, PGSIZE);
  
  // 更新PTE
  uint64 flags = (PTE_FLAGS(*pte) & ~PTE_COW) | PTE_W;
  *pte = PA2PTE((uint64)mem) | flags;
  
  // 刷新TLB
  sfence_vma();
  
  // 减少原页面引用计数
  decref_and_maybe_free((void*)pa);
  
  return 0;
}