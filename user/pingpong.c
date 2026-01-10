#include "kernel/types.h"
#include "user/user.h"

int main() {
    int fd[2];
    pipe(fd); 
    int pid = fork();

    if (pid == 0) {
        char received_byte;
        read(fd[0], &received_byte, 1);
        printf("%d: received ping\n", getpid());
        write(fd[1], &received_byte, 1);
        exit(0); 

    } else {
        write(fd[1], "X", 1);
        wait(0);
        char received_byte;
        read(fd[0], &received_byte, 1);
        printf("%d: received pong\n", getpid());
        exit(0);
    }
}