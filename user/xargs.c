#include "kernel/types.h"
#include "user/user.h"
#include "kernel/param.h"
int main(int argc, char *argv[]) {
    if (argc < 2) {
        fprintf(2, "Usage: xargs <command> [initial-args...]\n");
        exit(1);
    }
    char *exec_args[MAXARG];
    int exec_argc = 0;
    for (int i = 1; i < argc; i++) {//跳过xargs本身
        exec_args[exec_argc++] = argv[i];
    }
    char line_buf[512]; // 存放从 stdin 读取的一行
    int buf_pos = 0;
    char c;
    while (read(0, &c, 1) > 0) {
        if (c == '\n') {
            line_buf[buf_pos] = '\0';
            if (buf_pos > 0) { 
                exec_args[exec_argc] = malloc(strlen(line_buf) + 1);
                strcpy(exec_args[exec_argc], line_buf);
                exec_argc++;
                if (exec_argc >= MAXARG) {
                    fprintf(2, "xargs: too many args\n");
                    exit(1);
                }
                int pid = fork();
                if (pid == 0) {
                    exec_args[exec_argc] = 0; //以空指针结束
                    exec(exec_args[0], exec_args);//让他用现在的环境执行新的指令
                    // 如果exec失败
                    fprintf(2, "xargs: exec %s failed\n", exec_args[0]);
                    exit(1);
                } else if (pid > 0) {
                    wait(0);
                    // 释放为上一行参数分配的内存
                    free(exec_args[exec_argc - 1]);
                    exec_argc--; // 将参数计数回退到仅包含初始命令和参数的状态
                    buf_pos = 0; // 重置行缓冲区
                } else {
                    fprintf(2, "xargs: fork failed\n");
                    exit(1);
                }
            }
        }
        else {
            line_buf[buf_pos++] = c;
        }
    }

    if (buf_pos > 0) {
        line_buf[buf_pos] = '\0';
        if (buf_pos > 0) { 
                exec_args[exec_argc] = malloc(strlen(line_buf) + 1);
                strcpy(exec_args[exec_argc], line_buf);
                exec_argc++;
                if (exec_argc >= MAXARG) {
                    fprintf(2, "xargs: too many args\n");
                    exit(1);
                }
                int pid = fork();
                if (pid == 0) {
                    exec_args[exec_argc] = 0;
                    exec(exec_args[0], exec_args);
                    fprintf(2, "xargs: exec %s failed\n", exec_args[0]);
                    exit(1);
                } else if (pid > 0) {
                    wait(0);
                    free(exec_args[exec_argc - 1]);
                    exec_argc--;
                    buf_pos = 0;
                } else {
                    fprintf(2, "xargs: fork failed\n");
                    exit(1);
                }
            }
    }
    exit(0);
}