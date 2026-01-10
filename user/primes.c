#include "kernel/types.h"
#include "user/user.h"

void prime_process(int read_fd) {
    int prime_num;
    int num;
    if (read(read_fd, &prime_num, sizeof(int)) <= 0) {
        return;
    }
    printf("prime %d\n", prime_num);
    int pipe_fd[2];
    pipe(pipe_fd);
    int pid = fork();

    if (pid < 0) {
        fprintf(2, "fork failed in prime_process\n");
        exit(1);
    } else if (pid == 0) {
        close(read_fd);
        close(pipe_fd[1]);
        prime_process(pipe_fd[0]);
        exit(0);
    } else {
        close(pipe_fd[0]);
        while (read(read_fd, &num, sizeof(int)) > 0) {
            if (num % prime_num != 0) {
                write(pipe_fd[1], &num, sizeof(int));
            }
        }
        close(read_fd);
        close(pipe_fd[1]);
        wait(0);
        return;
    }
}

int main() {
    int initial_pipe[2];
    pipe(initial_pipe);
    int pid = fork();
    if (pid < 0) {
        fprintf(2, "fork failed in main\n");
        exit(1);
    } else if (pid == 0) {
        close(initial_pipe[1]);
        prime_process(initial_pipe[0]);
        exit(0);
    } else {
        close(initial_pipe[0]);
        for(int i = 2 ; i <= 35 ; i ++){
            write(initial_pipe[1] , &i , sizeof(int));
        }
        close(initial_pipe[1]);
        wait(0);
        exit(0);
    }
}