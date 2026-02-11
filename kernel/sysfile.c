//
// File-system system calls.
// Mostly argument checking, since we don't trust
// user code, and calls into file.c and fs.c.
//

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

// 辅助函数：递归跟随符号链接
static struct inode*
follow_symlink(struct inode *ip, int omode, int depth)
{
  // 防止无限循环
  if(depth > 10) {
    printf("follow_symlink: depth limit exceeded\n");
    iunlockput(ip);
    return 0;
  }
  
  // 读取符号链接的目标路径
  char target[MAXPATH];
  
  // 使用memset清零
  memset(target, 0, MAXPATH);
  
  printf("follow_symlink: depth=%d, reading symlink content\n", depth);
  
  // 读取符号链接内容（目标路径）
  int bytes_read = readi(ip, 0, (uint64)target, 0, MAXPATH);
  if(bytes_read < 0) {
    printf("follow_symlink: readi failed\n");
    iunlockput(ip);
    return 0;
  }
  
  printf("follow_symlink: target='%s'\n", target);
  
  // 释放当前inode
  iunlockput(ip);
  
  // 查找目标路径
  begin_op();
  printf("follow_symlink: looking up target '%s'\n", target);
  struct inode *next = namei(target);
  if(next == 0) {
    printf("follow_symlink: target not found\n");
    end_op();
    return 0;
  }
  
  ilock(next);
  end_op();
  
  printf("follow_symlink: found target, type=%d\n", next->type);
  
  // 如果目标也是符号链接，递归跟随
  if(next->type == T_SYMLINK && !(omode & O_NOFOLLOW)) {
    printf("follow_symlink: target is also symlink, recursing\n");
    return follow_symlink(next, omode, depth + 1);
  }
  
  printf("follow_symlink: returning final inode type=%d\n", next->type);
  return next;
}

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

// Create the path new as a link to the same inode as old.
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

// Is the directory dp empty except for "." and ".." ?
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

  // Cannot unlink "." or "..".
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

  printf("create: path='%s', type=%d\n", path, type);
  
  if((dp = nameiparent(path, name)) == 0) {
    printf("create: nameiparent failed\n");
    return 0;
  }

  printf("create: parent inode found, name='%s'\n", name);
  ilock(dp);

  if((ip = dirlookup(dp, name, 0)) != 0){
    printf("create: file already exists, type=%d\n", ip->type);
    iunlockput(dp);
    ilock(ip);
    // 允许创建符号链接，或者普通文件/设备文件
    if((type == T_FILE && (ip->type == T_FILE || ip->type == T_DEVICE)) ||
      (type == T_SYMLINK && ip->type == T_SYMLINK)) {
      printf("create: returning existing inode\n");
      return ip;
    }
    printf("create: type mismatch, existing type=%d, requested type=%d\n", ip->type, type);
    iunlockput(ip);
    return 0;
  }

  printf("create: allocating new inode\n");
  if((ip = ialloc(dp->dev, type)) == 0){
    printf("create: ialloc failed\n");
    iunlockput(dp);
    return 0;
  }

  printf("create: new inode allocated\n");
  ilock(ip);
  ip->major = major;
  ip->minor = minor;
  ip->nlink = 1;
  iupdate(ip);

  if(type == T_DIR){  // Create . and .. entries.
    // No ip->nlink++ for ".": avoid cyclic ref count.
    if(dirlink(ip, ".", ip->inum) < 0 || dirlink(ip, "..", dp->inum) < 0)
      goto fail;
  }

  printf("create: linking to parent directory\n");
  if(dirlink(dp, name, ip->inum) < 0)
    goto fail;

  if(type == T_DIR){
    // now that success is guaranteed:
    dp->nlink++;  // for ".."
    iupdate(dp);
  }

  iunlockput(dp);

  printf("create: success, returning inode\n");
  return ip;

 fail:
  // something went wrong. de-allocate ip.
  printf("create: failed, deallocating\n");
  ip->nlink = 0;
  iupdate(ip);
  iunlockput(ip);
  iunlockput(dp);
  return 0;
}

// 计算字符串长度的辅助函数
static int
string_length(const char *s)
{
  int len = 0;
  while(s[len] != '\0' && len < MAXPATH) {
    len++;
  }
  return len;
}

// 符号链接系统调用实现
uint64
sys_symlink(void)
{
  char target[MAXPATH], path[MAXPATH];
  struct inode *ip;
  
  // 获取参数
  if(argstr(0, target, MAXPATH) < 0 || argstr(1, path, MAXPATH) < 0)
    return -1;
  
  printf("sys_symlink: creating symlink '%s' -> '%s'\n", path, target);
  
  printf("sys_symlink: calling begin_op()\n");
  begin_op();
  printf("sys_symlink: begin_op() returned\n");
  
  // 创建符号链接文件 - create() 返回已锁定的inode
  printf("sys_symlink: calling create()\n");
  ip = create(path, T_SYMLINK, 0, 0);
  printf("sys_symlink: create() returned, ip=%p\n", ip);
  if(ip == 0) {
    printf("sys_symlink: create failed\n");
    end_op();
    return -1;
  }
  
  // 注意：create() 已经锁定了inode，不需要再次调用ilock()
  printf("sys_symlink: create() already locked the inode, skipping ilock()\n");
  
  // 计算目标路径长度
  int target_len = string_length(target);
  printf("sys_symlink: target_len=%d\n", target_len);
  
  // 将目标路径写入符号链接文件的数据块
  printf("sys_symlink: calling writei()\n");
  int bytes_written = writei(ip, 0, (uint64)target, 0, target_len + 1);
  printf("sys_symlink: writei() returned, bytes_written=%d\n", bytes_written);
  if(bytes_written < 0) {
    printf("sys_symlink: writei failed, wrote %d bytes\n", bytes_written);
    iunlockput(ip);
    end_op();
    return -1;
  }
  
  printf("sys_symlink: wrote %d bytes to symlink\n", bytes_written);
  
  printf("sys_symlink: calling iunlockput()\n");
  iunlockput(ip);
  printf("sys_symlink: calling end_op()\n");
  end_op();
  
  printf("sys_symlink: success\n");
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

  printf("sys_open: opening '%s' with omode=0x%x\n", path, omode);
  
  begin_op();

  if(omode & O_CREATE){
    printf("sys_open: O_CREATE flag set\n");
    ip = create(path, T_FILE, 0, 0);
    if(ip == 0){
      printf("sys_open: create failed\n");
      end_op();
      return -1;
    }
  } else {
    if((ip = namei(path)) == 0){
      printf("sys_open: namei failed for '%s'\n", path);
      end_op();
      return -1;
    }
    ilock(ip);
    
    printf("sys_open: found inode type=%d\n", ip->type);
    
    // 处理符号链接
    if(ip->type == T_SYMLINK && !(omode & O_NOFOLLOW)) {
      printf("sys_open: following symlink\n");
      // 递归跟随符号链接
      ip = follow_symlink(ip, omode, 0);
      if(ip == 0) {
        printf("sys_open: follow_symlink failed\n");
        end_op();
        return -1;
      }
    }
    
    if(ip->type == T_DIR && omode != O_RDONLY){
      printf("sys_open: cannot write to directory\n");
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

  printf("sys_open: success, fd=%d\n", fd);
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