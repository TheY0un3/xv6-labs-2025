#include "types.h"
#include "riscv.h"
#include "defs.h"
#include "param.h"
#include "stat.h"
#include "spinlock.h"
#include "proc.h"
#include "fs.h"
#include "sleeplock.h"
#include "file.h"
#include "fcntl.h"
#include "memlayout.h"

// Fetch the nth word-sized system call argument as a file descriptor
// and return both the descriptor and the corresponding struct file.
static int
argfd(int n, int *pfd, struct file **pf)
{
  int fd;
  struct file *f;

  argint(n, &fd);
  if(fd < 0 || fd >= NOFILE || (f=myproc()->ofile[fd]) == 0)
    return -1;
  if(pfd)
    *pfd = fd;
  if(pf)
    *pf = f;
  return 0;
}

// Allocate a file descriptor for the given file.
// Takes over file reference from caller on success.
static int
fdalloc(struct file *f)
{
  int fd;
  struct proc *p = myproc();

  for(fd = 0; fd < NOFILE; fd++){
    if(p->ofile[fd] == 0){
      p->ofile[fd] = f;
      return fd;
    }
  }
  return -1;
}

uint64
sys_dup(void)
{
  struct file *f;
  int fd;

  if(argfd(0, 0, &f) < 0)
    return -1;
  if((fd=fdalloc(f)) < 0)
    return -1;
  filedup(f);
  return fd;
}

uint64
sys_read(void)
{
  struct file *f;
  int n;
  uint64 p;

  argaddr(1, &p);
  argint(2, &n);
  if(argfd(0, 0, &f) < 0)
    return -1;
  return fileread(f, p, n);
}

uint64
sys_write(void)
{
  struct file *f;
  int n;
  uint64 p;
  
  argaddr(1, &p);
  argint(2, &n);
  if(argfd(0, 0, &f) < 0)
    return -1;

  if(p >= KERNBASE || p + n >= KERNBASE) {
    return -1; 
  }

  return filewrite(f, p, n);
}

uint64
sys_close(void)
{
  int fd;
  struct file *f;

  if(argfd(0, &fd, &f) < 0)
    return -1;
  myproc()->ofile[fd] = 0;
  fileclose(f);
  return 0;
}

uint64
sys_fstat(void)
{
  struct file *f;
  uint64 st; // user pointer to struct stat

  argaddr(1, &st);
  if(argfd(0, 0, &f) < 0)
    return -1;
  return filestat(f, st);
}

uint64
sys_link(void)
{
  char name[DIRSIZ], new[MAXPATH], old[MAXPATH];
  struct inode *dp, *ip;

  if(argstr(0, old, MAXPATH) < 0 || argstr(1, new, MAXPATH) < 0)
    return -1;

  begin_op();
  if((ip = namei(old)) == 0){
    end_op();
    return -1;
  }

  ilock(ip);
  if(ip->type == T_DIR){
    iunlockput(ip);
    end_op();
    return -1;
  }

  ip->nlink++;
  iupdate(ip);
  iunlock(ip);

  if((dp = nameiparent(new, name)) == 0)
    goto bad;
  ilock(dp);
  if(dp->dev != ip->dev || dirlink(dp, name, ip->inum) < 0){
    iunlockput(dp);
    goto bad;
  }
  iunlockput(dp);
  iput(ip);

  end_op();

  return 0;

bad:
  ilock(ip);
  ip->nlink--;
  iupdate(ip);
  iunlockput(ip);
  end_op();
  return -1;
}

static int
isdirempty(struct inode *dp)
{
  int off;
  struct dirent de;

  for(off=2*sizeof(de); off<dp->size; off+=sizeof(de)){
    if(readi(dp, 0, (uint64)&de, off, sizeof(de)) != sizeof(de))
      panic("isdirempty: readi");
    if(de.inum != 0)
      return 0;
  }
  return 1;
}

uint64
sys_unlink(void)
{
  struct inode *ip, *dp;
  struct dirent de;
  char name[DIRSIZ], path[MAXPATH];
  uint off;

  if(argstr(0, path, MAXPATH) < 0)
    return -1;

  begin_op();
  if((dp = nameiparent(path, name)) == 0){
    end_op();
    return -1;
  }

  ilock(dp);

  if(namecmp(name, ".") == 0 || namecmp(name, "..") == 0)
    goto bad;

  if((ip = dirlookup(dp, name, &off)) == 0)
    goto bad;
  ilock(ip);

  if(ip->nlink < 1)
    panic("unlink: nlink < 1");
  if(ip->type == T_DIR && !isdirempty(ip)){
    iunlockput(ip);
    goto bad;
  }

  memset(&de, 0, sizeof(de));
  if(writei(dp, 0, (uint64)&de, off, sizeof(de)) != sizeof(de))
    panic("unlink: writei");
  if(ip->type == T_DIR){
    dp->nlink--;
    iupdate(dp);
  }
  iunlockput(dp);

  ip->nlink--;
  iupdate(ip);
  iunlockput(ip);

  end_op();

  return 0;

bad:
  iunlockput(dp);
  end_op();
  return -1;
}

static struct inode*
create(char *path, short type, short major, short minor)
{
  struct inode *ip, *dp;
  char name[DIRSIZ];

  if((dp = nameiparent(path, name)) == 0)
    return 0;

  ilock(dp);

  if((ip = dirlookup(dp, name, 0)) != 0){
    iunlockput(dp);
    ilock(ip);
    if(type == T_FILE && (ip->type == T_FILE || ip->type == T_DEVICE))
      return ip;
    iunlockput(ip);
    return 0;
  }

  if((ip = ialloc(dp->dev, type)) == 0){
    iunlockput(dp);
    return 0;
  }

  ilock(ip);
  ip->major = major;
  ip->minor = minor;
  ip->nlink = 1;
  iupdate(ip);

  if(type == T_DIR){
    if(dirlink(ip, ".", ip->inum) < 0 || dirlink(ip, "..", dp->inum) < 0)
      goto fail;
  }

  if(dirlink(dp, name, ip->inum) < 0)
    goto fail;

  if(type == T_DIR){
    dp->nlink++;
    iupdate(dp);
  }

  iunlockput(dp);

  return ip;

 fail:
  ip->nlink = 0;
  iupdate(ip);
  iunlockput(ip);
  iunlockput(dp);
  return 0;
}

uint64
sys_open(void)
{
  char path[MAXPATH];
  int fd, omode;
  struct file *f;
  struct inode *ip;
  int n;

  argint(1, &omode);
  if((n = argstr(0, path, MAXPATH)) < 0)
    return -1;

  begin_op();

  if(omode & O_CREATE){
    ip = create(path, T_FILE, 0, 0);
    if(ip == 0){
      end_op();
      return -1;
    }
  } else {
    if((ip = namei(path)) == 0){
      end_op();
      return -1;
    }
    ilock(ip);
    if(ip->type == T_DIR && omode != O_RDONLY){
      iunlockput(ip);
      end_op();
      return -1;
    }
  }

  if(ip->type == T_DEVICE && (ip->major < 0 || ip->major >= NDEV)){
    iunlockput(ip);
    end_op();
    return -1;
  }

  if((f = filealloc()) == 0 || (fd = fdalloc(f)) < 0){
    if(f)
      fileclose(f);
    iunlockput(ip);
    end_op();
    return -1;
  }

  if(ip->type == T_DEVICE){
    f->type = FD_DEVICE;
    f->major = ip->major;
  } else {
    f->type = FD_INODE;
    f->off = 0;
  }
  f->ip = ip;
  f->readable = !(omode & O_WRONLY);
  f->writable = (omode & O_WRONLY) || (omode & O_RDWR);

  if((omode & O_TRUNC) && ip->type == T_FILE){
    itrunc(ip);
  }

  iunlock(ip);
  end_op();

  return fd;
}

uint64
sys_mkdir(void)
{
  char path[MAXPATH];
  struct inode *ip;

  begin_op();
  if(argstr(0, path, MAXPATH) < 0 || (ip = create(path, T_DIR, 0, 0)) == 0){
    end_op();
    return -1;
  }
  iunlockput(ip);
  end_op();
  return 0;
}

uint64
sys_mknod(void)
{
  struct inode *ip;
  char path[MAXPATH];
  int major, minor;

  begin_op();
  argint(1, &major);
  argint(2, &minor);
  if((argstr(0, path, MAXPATH)) < 0 ||
     (ip = create(path, T_DEVICE, major, minor)) == 0){
    end_op();
    return -1;
  }
  iunlockput(ip);
  end_op();
  return 0;
}

uint64
sys_chdir(void)
{
  char path[MAXPATH];
  struct inode *ip;
  struct proc *p = myproc();
  
  begin_op();
  if(argstr(0, path, MAXPATH) < 0 || (ip = namei(path)) == 0){
    end_op();
    return -1;
  }
  ilock(ip);
  if(ip->type != T_DIR){
    iunlockput(ip);
    end_op();
    return -1;
  }
  iunlock(ip);
  iput(p->cwd);
  end_op();
  p->cwd = ip;
  return 0;
}

uint64
sys_exec(void)
{
  char path[MAXPATH], *argv[MAXARG];
  int i;
  uint64 uargv, uarg;

  argaddr(1, &uargv);
  if(argstr(0, path, MAXPATH) < 0) {
    return -1;
  }
  memset(argv, 0, sizeof(argv));
  for(i=0;; i++){
    if(i >= NELEM(argv)){
      goto bad;
    }
    if(fetchaddr(uargv+sizeof(uint64)*i, (uint64*)&uarg) < 0){
      goto bad;
    }
    if(uarg == 0){
      argv[i] = 0;
      break;
    }
    argv[i] = kalloc();
    if(argv[i] == 0)
      goto bad;
    if(fetchstr(uarg, argv[i], PGSIZE) < 0)
      goto bad;
  }

  int ret = kexec(path, argv);

  for(i = 0; i < NELEM(argv) && argv[i] != 0; i++)
    kfree(argv[i]);

  return ret;

 bad:
  for(i = 0; i < NELEM(argv) && argv[i] != 0; i++)
    kfree(argv[i]);
  return -1;
}

uint64
sys_pipe(void)
{
  uint64 fdarray; // user pointer to array of two integers
  struct file *rf, *wf;
  int fd0, fd1;
  struct proc *p = myproc();

  argaddr(0, &fdarray);
  if(pipealloc(&rf, &wf) < 0)
    return -1;
  fd0 = -1;
  if((fd0 = fdalloc(rf)) < 0 || (fd1 = fdalloc(wf)) < 0){
    if(fd0 >= 0)
      p->ofile[fd0] = 0;
    fileclose(rf);
    fileclose(wf);
    return -1;
  }
  if(copyout(p->pagetable, fdarray, (char*)&fd0, sizeof(fd0)) < 0 ||
     copyout(p->pagetable, fdarray+sizeof(fd0), (char *)&fd1, sizeof(fd1)) < 0){
    p->ofile[fd0] = 0;
    p->ofile[fd1] = 0;
    fileclose(rf);
    fileclose(wf);
    return -1;
  }
  return 0;
}

// ============= mmap 和 munmap 实现 =============

static struct vma*
find_free_vma(struct proc *p)
{
  for(int i = 0; i < NVMA; i++) {
    if(p->vma[i].used == 0) {
      return &p->vma[i];
    }
  }
  return 0;
}

uint64
sys_mmap(void)
{
  uint64 addr;
  int len, prot, flags, fd;
  off_t offset;
  struct file *f;
  struct proc *p = myproc();
  
  argaddr(0, &addr);
  argint(1, &len);
  argint(2, &prot);
  argint(3, &flags);
  if(argfd(4, &fd, &f) < 0) {
    return -1;
  }
  argaddr(5, (uint64*)&offset);
  
  if(len == 0) {
    return -1;
  }
  
  if(flags == MAP_SHARED) {
    if((prot & PROT_WRITE) && !f->writable) {
      return -1;
    }
  }
  
  if(!f->readable) {
    return -1;
  }
  
  struct vma *vma = find_free_vma(p);
  if(vma == 0) {
    return -1;
  }
  
  uint64 map_addr = PGROUNDUP(p->sz);
  uint64 map_len = PGROUNDUP(len);
  
  if(map_addr + map_len > TRAMPOLINE) {
    return -1;
  }
  
  if(p->mmap_base == 0 || map_addr < p->mmap_base) {
    p->mmap_base = map_addr;
  }
  
  p->sz = map_addr + map_len;
  
  char *dirty = kalloc();
  if(dirty == 0) {
    return -1;
  }
  memset(dirty, 0, PGSIZE);
  
  vma->used = 1;
  vma->addr = map_addr;
  vma->len = map_len;
  vma->prot = prot;
  vma->flags = flags;
  vma->f = filedup(f);
  vma->offset = offset;
  vma->dirty = dirty;
  
  return map_addr;
}

static void
writeback_shared_page(struct proc *p, struct vma *vma, uint64 va)
{
  if(vma->flags != MAP_SHARED) {
    return;
  }
  
  pte_t *pte = walk(p->pagetable, va, 0);
  if(pte == 0 || (*pte & PTE_V) == 0) {
    return;
  }
  
  uint64 offset = va - vma->addr;
  int page_idx = offset / PGSIZE;
  int byte_idx = page_idx / 8;
  int bit_idx = page_idx % 8;
  
  if(vma->dirty == 0) {
    return;
  }
  
  if((vma->dirty[byte_idx] & (1 << bit_idx)) == 0) {
    return;
  }
  
  uint64 pa = PTE2PA(*pte);
  uint64 file_offset = vma->offset + offset;
  
  begin_op();
  ilock(vma->f->ip);
  
  int n = PGSIZE;
  if(file_offset + n > vma->f->ip->size) {
    n = vma->f->ip->size - file_offset;
  }
  
  if(n > 0) {
    writei(vma->f->ip, 0, pa, file_offset, n);
  }
  
  iupdate(vma->f->ip);
  iunlock(vma->f->ip);
  end_op();
  
  vma->dirty[byte_idx] &= ~(1 << bit_idx);
}

uint64
sys_munmap(void)
{
  uint64 addr;
  int len;
  struct proc *p = myproc();
  
  argaddr(0, &addr);
  argint(1, &len);
  
  if(len == 0) return -1;
  
  addr = PGROUNDDOWN(addr);
  len = PGROUNDUP(len);
  uint64 end = addr + len;
  
  for(int i = 0; i < NVMA; i++) {
    if(!p->vma[i].used) continue;
    
    struct vma *vma = &p->vma[i];
    uint64 vma_start = vma->addr;
    uint64 vma_end = vma->addr + vma->len;
    
    if(end <= vma_start || addr >= vma_end) continue;
    
    uint64 unmap_start = addr < vma_start ? vma_start : addr;
    uint64 unmap_end = end > vma_end ? vma_end : end;
    uint64 unmap_len = unmap_end - unmap_start;
    
    // 1. 写回脏页
    if(vma->flags == MAP_SHARED) {
      for(uint64 va = unmap_start; va < unmap_end; va += PGSIZE) {
        writeback_shared_page(p, vma, va);
      }
    }
    
    // 2. 释放物理内存
    for(uint64 va = unmap_start; va < unmap_end; va += PGSIZE) {
      pte_t *pte = walk(p->pagetable, va, 0);
      if(pte && (*pte & PTE_V)) {
        kfree((void*)PTE2PA(*pte));
        *pte = 0;
      }
    }
    
    // 3. 更新 VMA 元数据
    if(unmap_start == vma_start && unmap_end == vma_end) {
      // 全部释放
      if(vma->f) fileclose(vma->f);
      if(vma->dirty) kfree(vma->dirty);
      memset(vma, 0, sizeof(*vma));
    } 
    else if(unmap_start == vma_start) {
      // ✅ 释放开头：必须移动脏页位图！
      if(vma->dirty) {
         uint64 shift = unmap_len / PGSIZE;
         uint64 new_len_pages = (vma->len - unmap_len) / PGSIZE;
         // 将后面的位向前移动
         for(int k = 0; k < new_len_pages; k++) {
             int src = k + shift;
             int dst = k;
             int src_byte = src / 8;
             int src_bit  = src % 8;
             int dst_byte = dst / 8;
             int dst_bit  = dst % 8;
             
             if(vma->dirty[src_byte] & (1 << src_bit)) {
                 vma->dirty[dst_byte] |= (1 << dst_bit);
             } else {
                 vma->dirty[dst_byte] &= ~(1 << dst_bit);
             }
         }
      }

      vma->addr = unmap_end;
      vma->len -= unmap_len;
      vma->offset += unmap_len;
    } 
    else if(unmap_end == vma_end) {
      // 释放结尾
      vma->len -= unmap_len;
    } 
  }
  
  return 0;
}

int
mmap_fault(struct proc *p, uint64 va, int write)
{
  struct vma *vma = 0;
  
  if(va >= MAXVA || va < PGROUNDDOWN(p->trapframe->sp)) {
    return -1;
  }
  
  for(int i = 0; i < NVMA; i++) {
    if(p->vma[i].used) {
      if(va >= p->vma[i].addr && va < p->vma[i].addr + p->vma[i].len) {
        vma = &p->vma[i];
        break;
      }
    }
  }
  
  if(vma == 0) {
    return -1;
  }
  
  // 1. 检查权限
  // 如果是读操作，但VMA没有读权限
  if(!write && !(vma->prot & PROT_READ)) return -1;
  // 如果是写操作，但VMA没有写权限
  if(write && !(vma->prot & PROT_WRITE)) return -1;
  
  uint64 fault_page = PGROUNDDOWN(va);
  uint64 offset = fault_page - vma->addr;
  
  pte_t *pte = walk(p->pagetable, fault_page, 0);
  if(pte != 0 && (*pte & PTE_V) != 0) {
    // 页面已存在（说明之前是只读映射），现在触发了写错误
    if(write && !(*pte & PTE_W) && (vma->prot & PROT_WRITE)) {
      *pte |= PTE_W; // 升级为可写
      
      // 标记脏页
      int page_idx = offset / PGSIZE;
      int byte_idx = page_idx / 8;
      int bit_idx = page_idx % 8;
      if(vma->dirty) {
        vma->dirty[byte_idx] |= (1 << bit_idx);
      }
      return 0;
    }
    return 0; // 其他情况（如重复读fault）直接返回
  }
  
  // 2. 分配新页
  char *mem = kalloc();
  if(mem == 0) {
    return -1;
  }
  memset(mem, 0, PGSIZE);
  
  struct file *f = vma->f;
  struct inode *ip = f->ip;
  
  int n = 0;
  uint64 file_offset = vma->offset + offset;
  if(file_offset < ip->size) {
    n = PGSIZE;
    if(file_offset + n > ip->size) {
      n = ip->size - file_offset;
    }
    
    ilock(ip);
    int r = readi(ip, 0, (uint64)mem, file_offset, n);
    iunlock(ip);
    
    if(r != n) {
      kfree(mem);
      return -1;
    }
  }
  
  // 3. 设置映射权限
  int perm = PTE_U | PTE_V;
  if(vma->prot & PROT_READ) perm |= PTE_R;
  if(vma->prot & PROT_EXEC) perm |= PTE_X;
  
  // 关键修正：即使允许写，如果当前是读缺页，也暂不给写权限
  // 这样下一次写操作时会再次触发fault，从而让我们有机会标记dirty bit
  if(write && (vma->prot & PROT_WRITE)) {
    perm |= PTE_W;
  }
  
  if(mappages(p->pagetable, fault_page, PGSIZE, (uint64)mem, perm) != 0) {
    kfree(mem);
    return -1;
  }
  
  // 如果是写操作导致的缺页，直接标记脏
  if(write && vma->flags == MAP_SHARED) {
    int page_idx = offset / PGSIZE;
    int byte_idx = page_idx / 8;
    int bit_idx = page_idx % 8;
    if(vma->dirty) {
      vma->dirty[byte_idx] |= (1 << bit_idx);
    }
  }
  
  return 0;
}