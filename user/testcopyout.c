// testcopyout.c
#include "kernel/types.h"
#include "user/user.h"
#include "kernel/fcntl.h"

int main()
{
  printf("Testing copyout with COW...\n");
  
  // 创建管道
  int fds[2];
  if(pipe(fds) < 0) {
    printf("pipe failed\n");
    exit(1);
  }
  
  // fork
  if(fork() == 0) {
    // 子进程：关闭写端，从管道读取
    close(fds[1]);
    
    char buf[100];
    int n = read(fds[0], buf, sizeof(buf));
    printf("Child read %d bytes: %s\n", n, buf);
    
    close(fds[0]);
    exit(0);
  }
  
  // 父进程：关闭读端，写入管道
  close(fds[0]);
  
  char *data = "Hello from parent with COW pages!";
  write(fds[1], data, strlen(data) + 1);
  
  close(fds[1]);
  wait(0);
  
  printf("Test passed\n");
  exit(0);
}