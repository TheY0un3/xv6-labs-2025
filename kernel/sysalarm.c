#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "proc.h"
#include "syscall.h"
#include "defs.h"

uint64
sys_sigalarm(void)
{
  int interval;
  uint64 handler;
  struct proc *p = myproc();
  
  // 在你的版本中，argint 和 argaddr 是 void 函数
  // 直接调用它们获取参数
  argint(0, &interval);
  argaddr(1, &handler);
  
  // 获取锁保护
  acquire(&p->lock);
  
  // 设置警报参数
  p->alarm_interval = interval;
  p->alarm_handler = handler;
  p->alarm_ticks = 0;  // 重置计数器
  
  // 如果 interval > 0，启用警报
  p->alarm_on = (interval > 0);
  
  // 确保 alarm_trapframe 初始化为 0
  if(p->alarm_trapframe) {
    kfree((void*)p->alarm_trapframe);
    p->alarm_trapframe = 0;
  }
  
  release(&p->lock);
  
  return 0;
}

uint64
sys_sigreturn(void)
{
  struct proc *p = myproc();
  
  if(p->alarm_trapframe == 0) {
    return 0;
  }
  
  // 保存原始的 a0 值
  uint64 original_a0 = p->alarm_trapframe->a0;
  
  // 恢复所有寄存器
  *p->trapframe = *p->alarm_trapframe;
  
  // 释放保存的 trapframe
  kfree((void*)p->alarm_trapframe);
  p->alarm_trapframe = 0;
  
  // 重新启动警报计数
  p->alarm_ticks = 0;
  
  // 返回原始 a0 值
  return original_a0;
}